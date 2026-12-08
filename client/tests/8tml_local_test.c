#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "document.h"
#include "platform/dos.h"
#include "platform/package_paths.h"
#include "storage/local.h"
#ifdef S64_REU_BUFFER
#include "platform/reu.h"
static uint8_t reu[2][S64_BUFFER_CAPACITY];
static unsigned int load_calls, fail_load;
uint8_t s64_reu_store(uint8_t bank, uint16_t address, const void* data, uint16_t length)
{
    memcpy(reu[bank == S64_REU_DOCUMENT_ALTERNATE_BANK] + address, data, length);
    return 1u;
}
uint8_t s64_reu_load(uint8_t bank, uint16_t address, void* data, uint16_t length)
{
    if (++load_calls == fail_load) return 0u;
    memcpy(data, reu[bank == S64_REU_DOCUMENT_ALTERNATE_BANK] + address, length);
    return 1u;
}
#endif

#if defined(S64_REU_BUFFER) && defined(S64_INDEPENDENT_EDITOR)
#define FILE_CAPACITY (S64_BUFFER_CAPACITY + 1u)
#else
#define FILE_CAPACITY 10000u
#endif

static unsigned char file_data[FILE_CAPACITY];
static unsigned int file_length;
static char file_name[S64_LOCAL_FILENAME_CAPACITY];
static unsigned char file_exists;
static unsigned char temporary_data[FILE_CAPACITY];
static unsigned int temporary_length;
static char temporary_name[S64_LOCAL_FILENAME_CAPACITY + 4u];
static unsigned char temporary_exists;
static unsigned char backup_data[FILE_CAPACITY];
static unsigned int backup_length;
static char backup_name[S64_LOCAL_FILENAME_CAPACITY + 4u];
static unsigned char backup_exists;
static unsigned char fail_backup;
static unsigned char fail_restore;
static unsigned char fail_cleanup;
static unsigned char open_mode;
static unsigned int read_offset;
static unsigned int close_count;
static unsigned int write_open_count;
static unsigned int write_count;
static unsigned char fail_open_write;
static unsigned char fail_close;
static unsigned char fail_write;
static unsigned char fail_rename;
static unsigned char stat_count;
static unsigned char appear_on_second_stat;
static unsigned char docs_exists, in_docs;
static unsigned int docs_created, docs_selected, root_selected;

static void require(int condition, const char* message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void reply_status(S64UciReply* reply, const char* status)
{
    size_t length = strlen(status);
    size_t copy = length;

    reply->status_length = (uint16_t)length;
    if (reply->status == NULL || reply->status_capacity == 0u) return;
    if (copy >= reply->status_capacity) copy = reply->status_capacity - 1u;
    memcpy(reply->status, status, copy);
    reply->status[copy] = '\0';
}

static int part_equals(const S64UciCommandPart* part, const char* value)
{
    size_t length = strlen(value);
    return part->length == length && memcmp(part->data, value, length) == 0;
}

static void copy_part(char* destination, size_t capacity, const S64UciCommandPart* part)
{
    require(part->length + 1u <= capacity, "mock filename capacity");
    memcpy(destination, part->data, part->length);
    destination[part->length] = '\0';
}

static S64UciResult mock_execute(
    const S64UciCommandPart* parts,
    uint8_t part_count,
    S64UciReply* reply
)
{
    uint8_t opcode = parts[0].data[1];
    uint16_t requested;
    unsigned int available;
    uint16_t delivered;
    const unsigned char* separator;
    S64UciResult result;

    require(parts[0].data[0] == S64_DOS_TARGET_PRIMARY, "DOS target");

    if (opcode == 0x11u) {
        require(part_count == 2u, "change dir parts");
        if (part_equals(&parts[1], S64_PACKAGE_DOCUMENTS_DIRECTORY)) {
            if (!docs_exists) { reply_status(reply, "83,NO SUCH DIRECTORY"); return S64_UCI_OK; }
            in_docs = 1u;
            ++docs_selected;
        } else {
            require(part_equals(&parts[1], S64_PACKAGE_DIRECTORY), "recovery uses package root");
            in_docs = 0u;
            ++root_selected;
        }
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }
    if (opcode == 0x16u) {
        require(part_count == 2u && !in_docs && part_equals(&parts[1], "docs"),
                "create docs only beneath package root");
        require(!docs_exists, "never create an existing docs directory");
        docs_exists = 1u;
        ++docs_created;
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    if (opcode == 0x08u) {
        require(part_count == 2u, "stat parts");
        if (appear_on_second_stat && ++stat_count == 2u) file_exists = 1u;
        reply_status(reply,
            ((file_exists && !strcmp((const char*)parts[1].data, file_name))
                || (temporary_exists && !strcmp((const char*)parts[1].data, temporary_name))
                || (backup_exists && !strcmp((const char*)parts[1].data, backup_name)))
            ? "00,OK" : "88,FILE NOT FOUND");
        return S64_UCI_OK;
    }

    if (opcode == 0x02u) {
        require(part_count == 2u, "open parts");
        if (parts[0].data[2] == 0x01u) {
            if (!file_exists || !part_equals(&parts[1], file_name)) {
                reply_status(reply, "88,FILE NOT FOUND");
                return S64_UCI_OK;
            }
            open_mode = 1u;
            read_offset = 0u;
        } else {
            ++write_open_count;
            if (fail_open_write) {
                fail_open_write = 0u;
                reply_status(reply, "74,DRIVE NOT READY");
                return S64_UCI_OK;
            }
            copy_part(temporary_name, sizeof(temporary_name), &parts[1]);
            temporary_length = 0u;
            temporary_exists = 1u;
            open_mode = 2u;
        }
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    if (opcode == 0x04u) {
        require(open_mode == 1u, "read file is open");
        requested = (uint16_t)(parts[0].data[2] | ((uint16_t)parts[0].data[3] << 8));
        available = file_length - read_offset;
        delivered = requested < available ? requested : (uint16_t)available;
        if (delivered != 0u && reply->data_sink != NULL) {
            result = reply->data_sink(
                file_data + read_offset,
                delivered,
                reply->data_context
            ) ? S64_UCI_OK : S64_UCI_CONSUMER_ABORTED;
            if (result != S64_UCI_OK) return result;
        }
        read_offset += delivered;
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    if (opcode == 0x05u) {
        require(open_mode == 2u && part_count == 2u, "write temp is open");
        require(parts[1].length <= S64_DOS_WRITE_CHUNK, "bounded DOS write");
        ++write_count;
        if (fail_write && --fail_write == 0u) {
            reply_status(reply, "87,ACCESS DENIED");
            return S64_UCI_OK;
        }
        require(temporary_length + parts[1].length <= sizeof(temporary_data), "temp capacity");
        memcpy(temporary_data + temporary_length, parts[1].data, parts[1].length);
        temporary_length += parts[1].length;
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    if (opcode == 0x03u) {
        open_mode = 0u;
        ++close_count;
        if (fail_close) {
            fail_close = 0u;
            return S64_UCI_TIMEOUT;
        }
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    if (opcode == 0x09u) {
        if (backup_exists && part_equals(&parts[1], backup_name)) {
            if (fail_cleanup) { reply_status(reply, "87,ACCESS DENIED"); return S64_UCI_OK; }
            backup_exists = 0u;
        }
        if (file_exists && part_equals(&parts[1], file_name)) file_exists = 0u;
        if (temporary_exists && part_equals(&parts[1], temporary_name)) temporary_exists = 0u;
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    if (opcode == 0x0au) {
        separator = parts[2].data;
        require(part_count == 4u && parts[2].length == 1u && separator[0] == 0u, "rename shape");
        if (file_exists && part_equals(&parts[1], file_name)) {
            if (fail_backup) { reply_status(reply, "87,ACCESS DENIED"); return S64_UCI_OK; }
            require(!backup_exists, "backup never overwrites an existing file");
            copy_part(backup_name, sizeof(backup_name), &parts[3]);
            memcpy(backup_data, file_data, file_length);
            backup_length = file_length;
            backup_exists = 1u;
            file_exists = 0u;
            reply_status(reply, "00,OK"); return S64_UCI_OK;
        }
        if (backup_exists && part_equals(&parts[1], backup_name)) {
            if (fail_restore) { reply_status(reply, "87,ACCESS DENIED"); return S64_UCI_OK; }
            require(!file_exists, "restore never overwrites a destination");
            copy_part(file_name, sizeof(file_name), &parts[3]);
            memcpy(file_data, backup_data, backup_length);
            file_length = backup_length;
            file_exists = 1u;
            backup_exists = 0u;
            reply_status(reply, "00,OK"); return S64_UCI_OK;
        }
        require(temporary_exists && part_equals(&parts[1], temporary_name), "rename temp source");
        require(!file_exists || !part_equals(&parts[3], file_name), "install never overwrites a destination");
        if (fail_rename) {
            reply_status(reply, "87,ACCESS DENIED");
            return S64_UCI_OK;
        }
        copy_part(file_name, sizeof(file_name), &parts[3]);
        memcpy(file_data, temporary_data, temporary_length);
        file_length = temporary_length;
        file_exists = 1u;
        temporary_exists = 0u;
        reply_status(reply, "00,OK");
        return S64_UCI_OK;
    }

    reply_status(reply, "99,UNKNOWN");
    return S64_UCI_OK;
}

static void set_file(const char* name, const char* contents)
{
    strcpy(file_name, name);
    file_length = (unsigned int)strlen(contents);
    memcpy(file_data, contents, file_length);
    file_exists = 1u;
}

static void insert_text(S64Buffer* buffer, const char* text)
{
    while (*text != '\0') {
        require(s64_buffer_insert(buffer, (unsigned char)*text), "insert fixture text");
        ++text;
    }
}

static void require_body(const S64Buffer* buffer, const char* expected, const char* message)
{
    unsigned int i;
    size_t length = strlen(expected);
    require(s64_buffer_length(buffer) == length, message);
    for (i = 0u; i < length; ++i) {
        require(s64_buffer_char_at(buffer, i) == (unsigned char)expected[i], message);
    }
}

static unsigned long file_checksum(void)
{
    unsigned long checksum = 0u;
    unsigned int i;
    for (i = 0u; i < file_length; ++i) checksum = checksum * 33u + file_data[i];
    return checksum;
}

/* Publisher receives source from disk/network rather than creating a header. */
static void prepare_empty_source(S64Buffer* body)
{
#ifdef S64_INDEPENDENT_PUBLISHER
    insert_text(body, "---\n8tml: 1\ntitle: Untitled\n---\n");
#else
    (void)body;
#endif
}

#define BODY_LINE "01234567890123456789012345678901234567890123456789012345678901234567890123456789\n"
#define SOURCE_BODY BODY_LINE BODY_LINE BODY_LINE BODY_LINE BODY_LINE BODY_LINE BODY_LINE

int main(void)
{
    static const char empty[] = "---\n8tml: 1\ntitle: Untitled\n---\n";
    static const char source[] =
        "---\n8tml: 1\n# preserve me\ntitle: Original\nX-future:  mixed : value  \n"
        "style: custom.8ss\n---\n<unknown>Literal</unknown>\n:::future data\nopaque\n:::\n" SOURCE_BODY;
    S64Dos dos;
    S64Buffer body;
    S64Document document;
    S64LocalDocument local;
    S64LocalResult result;
    unsigned int saved_length;
    unsigned long saved_checksum;
    unsigned char recovery_exists;
    char boundary[S64_LOCAL_FILENAME_CAPACITY];
    unsigned int stem_length = S64_LOCAL_FILENAME_CAPACITY - sizeof(".8tml");
#ifdef S64_REU_BUFFER
    unsigned int failure, save_loads, roots;
#endif

    s64_dos_init(&dos, mock_execute, S64_DOS_TARGET_PRIMARY);
    s64_buffer_init(&body);
    s64_document_init(&document, &body);
    prepare_empty_source(&body);
    s64_local_init(&local, &dos, &document);
    require_body(&body, empty, "new document contains editable 8TML header");
    set_file("old.8tml", empty);
    require(s64_local_open(&local, "old.8tml", 1u) == S64_LOCAL_IO_ERROR
        && !docs_exists && !docs_created,
        "source open does not silently fall back to old root or create docs");
    file_exists = 0u;
    require(s64_local_save_as(&local, "Empty", 0u) == S64_LOCAL_OK,
        "empty document saves");
    require(docs_exists && docs_created == 1u && in_docs && docs_selected,
        "first save creates docs and writes there");
    require(file_length == strlen(empty) && memcmp(file_data, empty, file_length) == 0,
        "empty save writes exact canonical source");
    require(strcmp(file_name, "Empty.8tml") == 0, "default extension is 8tml");

    set_file("source.8tml", source);
    require(s64_local_open(&local, "source.8tml", 1u) == S64_LOCAL_OK, "source opens");
    require_body(&body, source, "open preserves metadata and unknown markup");
    require(s64_local_open(&local, "source", 1u) == S64_LOCAL_IO_ERROR,
        "open does not guess an extension");
    require(s64_local_open(&local, "source.8tml", 1u) == S64_LOCAL_OK,
        "explicit source suffix reopens");
    require(strcmp(local.filename, "source.8tml") == 0,
        "explicit open retains complete save identity");
    require_body(&body, source, "extensionless open preserves source");
    require(close_count >= 2u, "disk handles closed");
    require(s64_local_open(&local, "missing.8tml", 1u) == S64_LOCAL_IO_ERROR,
        "missing source reports IO error");
    require(!s64_local_document_replaced(&local), "missing source does not replace document");
    require_body(&body, source, "missing source preserves complete document");
    write_count = 0u;
    require(s64_local_save(&local) == S64_LOCAL_OK, "unchanged source saves");
#ifdef S64_INDEPENDENT_EDITOR
    require(write_count == (strlen(source) + S64_DOS_WRITE_CHUNK - 1u) / S64_DOS_WRITE_CHUNK,
        "coalesced Save writes full DOS blocks and one final tail");
#endif
    require(file_length == strlen(source) && memcmp(file_data, source, file_length) == 0,
        "save does not reconstruct metadata or markup");
    require(s64_buffer_move_cursor(&body, s64_buffer_length(&body)), "move to source end");
    insert_text(&body, "Edited body\n");
    require(s64_local_save(&local) == S64_LOCAL_OK, "edited source saves");
    require(s64_local_open(&local, "source.8tml", 1u) == S64_LOCAL_OK, "edited source reopens");
    require_body(&body,
        "---\n8tml: 1\n# preserve me\ntitle: Original\nX-future:  mixed : value  \n"
        "style: custom.8ss\n---\n<unknown>Literal</unknown>\n:::future data\nopaque\n:::\n" SOURCE_BODY "Edited body\n",
        "edit and reopen preserves all original source");
    saved_length = file_length;
    saved_checksum = file_checksum();
    require(s64_local_save_as(&local, "source.8tml", 0u) == S64_LOCAL_EXISTS,
        "overwrite requires approval");
    require(!temporary_exists && file_length == saved_length && file_checksum() == saved_checksum,
        "overwrite refusal preserves disk");
    file_exists = 0u;
    stat_count = 0u;
    appear_on_second_stat = 1u;
    require(s64_local_save_as(&local, "source.8tml", 0u) == S64_LOCAL_EXISTS,
        "late destination appearance refuses overwrite");
    require(file_exists && !temporary_exists && file_checksum() == saved_checksum,
        "late collision preserves original without temporary output");
    appear_on_second_stat = 0u;
    strcpy(temporary_name, "source.8tml.tmp");
    memcpy(temporary_data, "recoverable", 11u);
    temporary_length = 11u;
    temporary_exists = 1u;
    require(s64_local_save(&local) == S64_LOCAL_RECOVERY_CONFLICT, "existing temp blocks save");
    require(temporary_exists && temporary_length == 11u
        && !memcmp(temporary_data, "recoverable", 11u)
        && file_exists && file_checksum() == saved_checksum,
        "existing recoverable temp and original stay byte exact");
    temporary_exists = 0u;
    fail_open_write = 1u;
    require(s64_local_save(&local) == S64_LOCAL_IO_ERROR && !fail_open_write
        && !temporary_exists && !open_mode && file_checksum() == saved_checksum,
        "temporary open failure preserves the original and leaves no handle");
    fail_write = 2u;
    require(s64_local_save_as(&local, "source.8tml", 1u) == S64_LOCAL_IO_ERROR,
        "mid-write replacement failure reported");
    require(!temporary_exists && !backup_exists && !open_mode
        && temporary_length > 0u && temporary_length < saved_length
        && file_length == saved_length && file_checksum() == saved_checksum,
        "mid-write failure preserves original and removes closed partial temp");
    require(s64_local_save_as(&local, "source.8tml", 1u) == S64_LOCAL_OK
        && !temporary_exists && !backup_exists && file_checksum() == saved_checksum,
        "replacement retries after a cleaned-up partial write");

    fail_close = 1u;
    require(s64_local_save_as(&local, "Copy", 0u) == S64_LOCAL_IO_ERROR,
        "lost close reply prevents installing a Save As destination");
    require(!strcmp(local.filename, "source.8tml") && file_length == saved_length
        && file_exists && file_checksum() == saved_checksum && !backup_exists
        && temporary_exists && !open_mode && !strcmp(temporary_name, "Copy.8tml.tmp")
        && temporary_length == saved_length && !memcmp(temporary_data, file_data, saved_length),
        "lost close reply preserves original and every completed temporary byte");
    require(s64_local_save_as(&local, "Copy", 0u) == S64_LOCAL_RECOVERY_CONFLICT
        && temporary_exists && !memcmp(temporary_data, file_data, saved_length),
        "Save As retry preserves unverified temporary for inspection");
    temporary_exists = 0u; /* Simulate manual recovery before other cases. */
    strcpy(backup_name, "source.8tml.bak");
    memcpy(backup_data, "old backup", 10u);
    backup_length = 10u;
    backup_exists = 1u;
    require(s64_local_save(&local) == S64_LOCAL_RECOVERY_CONFLICT, "existing backup blocks save");
    require(backup_exists && backup_length == 10u && !memcmp(backup_data, "old backup", 10u)
        && !temporary_exists && file_checksum() == saved_checksum,
        "backup collision preserves all disk bytes");
    backup_exists = 0u;
    require(s64_buffer_move_cursor(&body, s64_buffer_length(&body)), "move before unsaved fault fixture");
    insert_text(&body, "Unsaved\n");
    fail_backup = 1u;
    require(s64_local_save(&local) == S64_LOCAL_IO_ERROR, "backup rename failure reported");
    require(file_exists && !backup_exists && temporary_exists && file_checksum() == saved_checksum,
        "backup failure keeps original and completed temporary");
    fail_backup = 0u;
    temporary_exists = 0u;
    fail_restore = 1u;
    fail_rename = 1u;
    require(s64_local_save(&local) == S64_LOCAL_RESTORE_FAILED, "rollback failure reported");
    require(!file_exists && backup_exists && temporary_exists && backup_length == saved_length
        && !memcmp(backup_data, file_data, saved_length)
        && temporary_length == saved_length + 8u
        && !memcmp(temporary_data + saved_length, "Unsaved\n", 8u),
        "rollback failure retains exact original backup and completed temporary");
    /* Simulate user restoration before continuing other independent cases. */
    fail_restore = 0u;
    fail_rename = 0u;
    backup_exists = 0u;
    temporary_exists = 0u;
    file_exists = 1u;
    fail_cleanup = 1u;
    require(s64_local_save(&local) == S64_LOCAL_SAVED_BACKUP, "backup cleanup failure reported");
    require(file_exists && backup_exists && !temporary_exists && file_length == saved_length + 8u
        && backup_length == saved_length && !memcmp(file_data + saved_length, "Unsaved\n", 8u),
        "cleanup failure retains installed source and original backup");
    require(s64_local_save(&local) == S64_LOCAL_RECOVERY_CONFLICT, "retry preserves retained backup");
    fail_cleanup = 0u;
    memcpy(file_data, backup_data, backup_length);
    file_length = backup_length;
    backup_exists = 0u;
    fail_rename = 1u;
    require(s64_local_save(&local) == S64_LOCAL_IO_ERROR, "rename failure reported");
    require(temporary_exists && open_mode == 0u, "rename failure retains closed recoverable temp");
    require(file_exists && file_length == saved_length && file_checksum() == saved_checksum,
        "failed replacement restores byte-exact original");
    fail_rename = 0u;
    strcpy(file_name, temporary_name);
    memcpy(file_data, temporary_data, temporary_length);
    file_length = temporary_length;
    file_exists = 1u;
    temporary_exists = 0u;
    require(s64_local_open(&local, file_name, 1u) == S64_LOCAL_OK,
        "retained temporary source reopens");
    require(s64_buffer_length(&body) == saved_length + 8u, "retained temp preserves full source");
    require(s64_local_save(&local) == S64_LOCAL_NO_FILENAME,
        "opened recoverable temp requires Save As");

    set_file("invalid.8tml", "---\n8tml: 2\n---\nwrong version\n");
    require(s64_local_open(&local, "invalid.8tml", 1u) == S64_LOCAL_INVALID_DOCUMENT,
        "invalid source rejected");
#if defined(S64_REU_BUFFER) && defined(S64_INDEPENDENT_EDITOR)
    require(!s64_local_document_replaced(&local) && !strcmp(local.filename, temporary_name)
        && s64_buffer_length(&body) == saved_length + 8u,
        "invalid streamed source preserves the open recovery copy");
#else
    require(s64_local_document_replaced(&local) && !s64_local_has_filename(&local),
        "invalid streamed source clears identity");
#endif
    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "new source succeeds");
    prepare_empty_source(&body);
    require_body(&body, empty, "new source restores canonical header");
    require(s64_buffer_move_cursor(&body, s64_buffer_length(&body)), "move past new header");
    insert_text(&body, "Recovery <future>source</future>\n");
    require(s64_local_new(&local, 0u) == S64_LOCAL_DIRTY, "dirty new requires discard");
    require(s64_local_save_recovery(&local) == S64_LOCAL_OK && !in_docs,
        "recovery snapshot stays at original package root");
    require(!s64_local_has_filename(&local), "recovery does not claim filename");
    recovery_exists = 0u;
    require(s64_local_recovery_exists(&local, &recovery_exists) == S64_LOCAL_OK && recovery_exists && !in_docs,
        "recovery lookup remains rooted at package");
    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "clear before recovery");
    require(s64_local_open_recovery(&local) == S64_LOCAL_OK && !in_docs,
        "recovery opens from original package root");
    require_body(&body, "---\n8tml: 1\ntitle: Untitled\n---\nRecovery <future>source</future>\n",
        "recovery preserves complete source");
    require(!s64_local_has_filename(&local), "recovered source requires Save As");
    require(s64_local_delete_recovery(&local) == S64_LOCAL_OK && !in_docs,
        "recovery deletion stays at package root");
    require(s64_local_save_as(&local, S64_LOCAL_RECOVERY_FILENAME, 1u) == S64_LOCAL_INVALID_ARGUMENT,
        "reserved recovery filename refused");

    file_exists = 0u;
    require(s64_local_save_as(&local, "UPPER.8TML", 0u) == S64_LOCAL_OK
        && strcmp(file_name, "UPPER.8TML") == 0, "uppercase suffix accepted exactly");
    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "new before filename tests");
    prepare_empty_source(&body);
    file_exists = 0u;
    require(s64_local_save_as(&local, "wrong.txt", 0u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_TEXT,
        "explicit text extension switches to literal text");
    require(strcmp(file_name, "wrong.txt") == 0 && !temporary_exists,
        "explicit text extension saved unchanged");
    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "return to 8TML");
    prepare_empty_source(&body);
    memset(boundary, 'x', stem_length);
    boundary[stem_length] = '\0';
    require(s64_local_save_as(&local, boundary, 0u) == S64_LOCAL_OK
        && strlen(file_name) == S64_LOCAL_FILENAME_CAPACITY - 1u,
        "longest extensionless basename fits exact capacity");
    require(s64_local_open(&local, file_name, 1u) == S64_LOCAL_OK,
        "longest fully named source opens");
    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "new before overflow");
    prepare_empty_source(&body);
    file_exists = 0u;
    boundary[stem_length] = 'x';
    boundary[stem_length + 1u] = '\0';
    result = s64_local_save_as(&local, boundary, 0u);
    require(result == S64_LOCAL_INVALID_ARGUMENT && !file_exists && !temporary_exists,
        "extension overflow rejected before disk writes");
    require(s64_local_open(&local, boundary, 1u) == S64_LOCAL_IO_ERROR,
        "extensionless open is exact and never expands");
    require(s64_local_save_as(&local, "../unsafe", 0u) == S64_LOCAL_INVALID_ARGUMENT
        && !temporary_exists, "parent-directory traversal rejected");
    require(s64_local_save_as(&local, "/sd/SEE64YOU/S64EDIT.PRG", 0u)
        == S64_LOCAL_INVALID_ARGUMENT, "Save As refuses absolute package path");
    require(s64_local_save_as(&local, "SYSTEM/S64MODEL.BIN", 0u)
        == S64_LOCAL_INVALID_ARGUMENT, "Save As refuses binary overlay suffix");
    require(s64_local_save_as(&local, "archive.v1/New", 0u) == S64_LOCAL_OK
        && strcmp(file_name, "archive.v1/New.8tml") == 0,
        "directory dot does not suppress suffix");
    require(s64_local_open(&local, "archive.v1/New.8tml", 1u) == S64_LOCAL_OK
        && strcmp(local.filename, "archive.v1/New.8tml") == 0,
        "explicit nested source opens");
    set_file("/sd/SEE64YOU/path.8tml", source);
    require(s64_local_open(&local, "/sd/SEE64YOU/path.8tml", 1u) == S64_LOCAL_OK,
        "absolute fully named source opens on explicit volume");
#ifdef S64_REU_BUFFER
    s64_buffer_find_byte(&body, 0u, 0u);
    load_calls = 0u;
    require(s64_local_save(&local) == S64_LOCAL_OK, "fault sweep baseline saves");
    save_loads = load_calls;
    saved_checksum = file_checksum(); saved_length = file_length;
    require(save_loads > 4u, "save sweep covers validation and serialization");
    for (failure = 1u; failure <= save_loads; ++failure) {
        require(s64_local_open(&local, "/sd/SEE64YOU/path.8tml", 1u) == S64_LOCAL_OK,
            "restore disk source before fault");
        s64_buffer_find_byte(&body, 0u, 0u);
        load_calls = 0u; fail_load = failure;
        require(s64_local_save(&local) != S64_LOCAL_OK, "reported REU fault prevents save");
        require(s64_buffer_read_error(&body) && file_length == saved_length
            && file_checksum() == saved_checksum && !backup_exists
            && !temporary_exists && !open_mode, "read fault leaves original exact and handles closed");
        roots = root_selected;
        require(s64_local_delete_recovery(&local) == S64_LOCAL_INVALID_DOCUMENT
            && roots == root_selected, "fault blocks recovery deletion before DOS access");
        fail_load = 0u;
    }
#endif

    /* Text filenames select one shared editor/codec without a fabricated header. */
    require(s64_local_new_kind(&local, S64_DOCUMENT_KIND_TEXT, 1u) == S64_LOCAL_OK
        && s64_buffer_length(&body) == 0u, "new plain text starts empty");
    file_exists = 0u;
    require(s64_local_save_as(&local, "notes", 0u) == S64_LOCAL_OK
        && !strcmp(file_name, "notes.txt") && file_length == 0u,
        "empty text saves with .txt default");
    set_file("README.md", "# Heading\nplain text\n");
    require(s64_local_open(&local, "README.md", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_TEXT, "markdown suffix is plain text");
    require(s64_local_save(&local) == S64_LOCAL_OK
        && !strcmp(file_name, "README.md"), "plain text retains explicit extension");
#if defined(S64_REU_BUFFER) && defined(S64_INDEPENDENT_EDITOR)
    {
        unsigned char previous[32];
        unsigned char after[32];
        unsigned int length = s64_buffer_length(&body);
        unsigned char bank = s64_buffer_document_bank;
        require(s64_buffer_move_cursor(&body, 4u) && s64_buffer_insert(&body, '!')
            && s64_buffer_move_cursor(&body, 2u), "stage Open with edits and a split gap");
        ++length;
        require(s64_buffer_read(&body, 0u, previous, sizeof(previous)) == length,
            "capture edited source");
        for (failure = 0u; failure < 3u; ++failure) {
            if (failure == 0u) set_file("invalid.8tml", "Missing header\n");
            if (failure == 1u) {
                set_file("invalid.8tml", "---\n8tml: 1\n---\nnew body\n");
                fail_close = 1u;
            }
            if (failure == 2u) {
                memset(file_data, 'x', sizeof(file_data));
                file_length = sizeof(file_data);
            }
            require(s64_local_open(&local, "invalid.8tml", 1u) != S64_LOCAL_OK
                && !s64_local_document_replaced(&local) && !open_mode,
                "failed Open closes its input without replacing the editor document");
            require(!strcmp(local.filename, "README.md") && document.kind == S64_DOCUMENT_KIND_TEXT
                && s64_buffer_cursor(&body) == 2u && s64_buffer_document_bank == bank
                && s64_buffer_read(&body, 0u, after, sizeof(after)) == length
                && memcmp(after, previous, length) == 0, "failed Open preserves text, filename, type and cursor");
        }
    }
#endif
    write_open_count = 0u;
    require(s64_local_save_as(&local, "bad.8tml", 0u) == S64_LOCAL_INVALID_DOCUMENT
        && document.kind == S64_DOCUMENT_KIND_TEXT && !temporary_exists && !write_open_count,
        "invalid 8TML rename refuses writes and retains kind");
    set_file("settings.ini", "options=1\n");
    require(s64_local_open(&local, "settings.ini", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_TEXT,
        "explicit ini extension remains generic text");
    set_file("LICENSE", "No extension\n");
    require(s64_local_open(&local, "LICENSE", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_TEXT
        && !strcmp(local.filename, "LICENSE"), "extensionless text opens exactly");
    set_file("style.8ss", "uninterpreted stylesheet data\n");
    require(s64_local_open(&local, "style.8ss", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_8SS, "stylesheet opens without 8TML header");
    require(s64_local_save(&local) == S64_LOCAL_OK
        && file_length == strlen("uninterpreted stylesheet data\n"),
        "stylesheet saves literal source");
    set_file("UPPER.8SS", "opaque style source\n");
    require(s64_local_open(&local, "UPPER.8SS", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_8SS,
        "uppercase stylesheet suffix selects 8SS");
    set_file("style.8ss.tmp", "partial style\n");
    require(s64_local_open(&local, "style.8ss.tmp", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_8SS, "8SS temp retains source kind");
    set_file("style.8ss.bak", "prior style\n");
    require(s64_local_open(&local, "style.8ss.bak", 1u) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_8SS, "8SS backup retains source kind");
    set_file("binary.dat", "x");
    file_data[0] = 0u;
    require(s64_local_open(&local, "binary.dat", 1u) == S64_LOCAL_INVALID_DOCUMENT,
        "binary control byte rejected for generic text");
    require(s64_local_new_kind(&local, S64_DOCUMENT_KIND_8SS, 1u) == S64_LOCAL_OK,
        "new 8SS creates empty stylesheet");
    insert_text(&body, "style text\n");
    file_exists = 0u;
    require(s64_local_save_recovery(&local) == S64_LOCAL_OK
        && !strcmp(file_name, S64_LOCAL_RECOVERY_8SS),
        "8SS recovery uses distinct root filename");
    require(s64_local_open_recovery(&local) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_8SS
        && !s64_local_has_filename(&local), "8SS recovery retains kind, needs Save As");
    require_body(&body, "style text\n", "8SS recovery preserves literal source");
    require(s64_local_delete_recovery(&local) == S64_LOCAL_OK,
        "8SS recovery can be cleared");
    require(s64_local_new_kind(&local, S64_DOCUMENT_KIND_TEXT, 1u) == S64_LOCAL_OK,
        "new text for recovery");
    insert_text(&body, "plain recovery\n");
    file_exists = 0u;
    require(s64_local_save_recovery(&local) == S64_LOCAL_OK
        && !strcmp(file_name, S64_LOCAL_RECOVERY_TEXT),
        "text recovery uses distinct root filename");
    require(s64_local_open_recovery(&local) == S64_LOCAL_OK
        && document.kind == S64_DOCUMENT_KIND_TEXT, "text recovery retains kind");
    require(s64_local_delete_recovery(&local) == S64_LOCAL_OK,
        "text recovery can be cleared");

    puts("8TML local document tests passed");
    return 0;
}
