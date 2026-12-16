#ifndef S64_LOCAL_DOCUMENT_FIXTURE_H
#define S64_LOCAL_DOCUMENT_FIXTURE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "document.h"
#include "platform/dos.h"
#include "platform/package_paths.h"
#include "storage/local.h"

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
#ifdef S64_DOCUMENT_8TML
static unsigned char docs_exists, in_docs;
static unsigned int docs_created, docs_selected, root_selected;
#endif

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

#ifdef S64_DOCUMENT_8TML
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
#endif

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

#endif
