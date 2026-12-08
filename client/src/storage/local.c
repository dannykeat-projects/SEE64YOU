#include "storage/local.h"
#ifdef S64_DOCUMENT_8TML
#include "platform/package_paths.h"
#endif
#ifdef S64_DOCUMENT_8TML
#include "charset.h"
#endif

#include <string.h>
#if defined(S64_DOCUMENT_8TML) && defined(S64_REU_BUFFER) && defined(S64_INDEPENDENT_EDITOR)
#define S64_LOCAL_STAGED_OPEN
#endif
#ifdef S64_STORAGE_READ_ONLY
#include "publisher/standard_publish_names.h"
#endif

#ifdef S64_DOCUMENT_8TML
#define SOURCE_EXTENSION ".8tml"
#else
#define SOURCE_EXTENSION ".s64"
#endif

enum { FILENAME_EXACT, FILENAME_SAVE_AS, FILENAME_OPEN };

#if defined(S64_DOCUMENT_8TML) && !defined(S64_STORAGE_READ_ONLY)
static const char* kind_extension(S64DocumentKind kind)
{
    if (kind == S64_DOCUMENT_KIND_8SS) return ".8ss";
    if (kind == S64_DOCUMENT_KIND_TEXT) return ".txt";
    return ".8tml";
}

static uint8_t native_suffix(const char* name, uint8_t length, const char* suffix)
{
    uint8_t offset, ascii;
    uint8_t suffix_length = (uint8_t)strlen(suffix);
    if (length < suffix_length) return 0u;
    for (offset = 0u; offset < suffix_length; ++offset) {
        if (!s64_charset_native_to_ascii(
                (uint8_t)name[length - suffix_length + offset], &ascii)
            || (ascii | 32u) != ((uint8_t)suffix[offset] | 32u)) return 0u;
    }
    return 1u;
}

static uint8_t recovery_name(const char* name)
{
    return strcmp(name, S64_LOCAL_RECOVERY_FILENAME) == 0
        || strcmp(name, S64_LOCAL_RECOVERY_8SS) == 0
        || strcmp(name, S64_LOCAL_RECOVERY_TEXT) == 0;
}

static S64DocumentKind filename_kind(const char* name)
{
    uint8_t length = (uint8_t)strlen(name);
    if (strcmp(name, S64_LOCAL_RECOVERY_FILENAME) == 0)
        return S64_DOCUMENT_KIND_8TML;
    if (strcmp(name, S64_LOCAL_RECOVERY_8SS) == 0)
        return S64_DOCUMENT_KIND_8SS;
    if (strcmp(name, S64_LOCAL_RECOVERY_TEXT) == 0)
        return S64_DOCUMENT_KIND_TEXT;
    if (native_suffix(name, length, ".tmp")
        || native_suffix(name, length, ".bak")) length -= 4u;
    if (native_suffix(name, length, ".8tml")) return S64_DOCUMENT_KIND_8TML;
    if (native_suffix(name, length, ".8ss")) return S64_DOCUMENT_KIND_8SS;
    return S64_DOCUMENT_KIND_TEXT;
}

#ifndef S64_STORAGE_READ_ONLY
static const char* recovery_filename(S64DocumentKind kind)
{
    if (kind == S64_DOCUMENT_KIND_8SS) return S64_LOCAL_RECOVERY_8SS;
    if (kind == S64_DOCUMENT_KIND_TEXT) return S64_LOCAL_RECOVERY_TEXT;
    return S64_LOCAL_RECOVERY_FILENAME;
}

/* Never discard or arbitrarily choose among multiple recoverable snapshots. */
static S64LocalResult find_recovery(S64LocalDocument* local, const char** filename)
{
    static const char* names[] = {
        S64_LOCAL_RECOVERY_FILENAME, S64_LOCAL_RECOVERY_8SS,
        S64_LOCAL_RECOVERY_TEXT
    };
    uint8_t i, exists;
    S64DosResult dos_result;
    *filename = 0;
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        dos_result = s64_dos_file_exists(local->dos, names[i], &exists);
        if (dos_result != S64_DOS_OK) {
            local->dos_result = dos_result;
            return S64_LOCAL_IO_ERROR;
        }
        if (exists) {
            if (*filename != 0) return S64_LOCAL_RECOVERY_CONFLICT;
            *filename = names[i];
        }
    }
    return S64_LOCAL_OK;
}
#endif
#endif

#ifdef S64_DOCUMENT_8TML
/* DOS's working directory is shared per target. Select it immediately before
 * each operation so Settings, Publisher and recovery can never redirect a
 * subsequent document write. Do not automatically migrate older files. */
static S64DosResult select_source_dir(S64Dos* dos, uint8_t create)
{
    S64DosResult result = s64_dos_change_dir(dos, S64_PACKAGE_DOCUMENTS_DIRECTORY);
#ifndef S64_STORAGE_READ_ONLY
    if (result == S64_DOS_NOT_FOUND && create) {
        result = s64_dos_change_dir(dos, S64_PACKAGE_DIRECTORY);
        if (result != S64_DOS_OK) return result;
        result = s64_dos_create_dir(dos, "docs");
        if (result != S64_DOS_OK) return result;
        return s64_dos_change_dir(dos, S64_PACKAGE_DOCUMENTS_DIRECTORY);
    }
#else
    (void)create;
#endif
    return result;
}

static S64DosResult select_recovery_dir(S64Dos* dos)
{
    return s64_dos_change_dir(dos, S64_PACKAGE_DIRECTORY);
}
#endif

typedef struct {
    S64Dos* dos;
    const char* pending_path;
    S64DosResult result;
} S64LocalWriteSink;

#if defined(S64_DOCUMENT_8TML) && defined(S64_STORAGE_READ_ONLY)
/* Read-only Publisher Open retains extensionless .8tml convenience. */
static uint8_t filename_copy(char* destination, const char* filename, uint8_t mode)
{
    /* Synchronous storage calls share this counter to keep cc65 stack/code fit. */
    static uint8_t length;
    uint8_t basename = 0u;
    uint8_t has_extension = 0u;
    char value;


#ifndef S64_DOCUMENT_8TML
    /* Extensionless legacy files retain their exact filename. */
    if (mode == FILENAME_OPEN) mode = FILENAME_EXACT;
#endif
    length = 0u;
    if (destination == 0 || filename == 0 || filename[0] == '\0') return 0u;

    while ((value = filename[length]) != '\0') {
        if (length >= S64_LOCAL_FILENAME_CAPACITY - 1u
            || value == '\r' || value == '\n') {
            return 0u;
        }
        if (value == '/' || value == '\\' || value == ':') {
            basename = length + 1u;
            has_extension = 0u;
        } else if (value == '.') {
            has_extension = 1u;
        }
        ++length;
    }

    strcpy(destination, filename);
    if (mode != FILENAME_EXACT) {
        if (basename == length) return 0u;
        if (!has_extension) {
            if (length > S64_LOCAL_FILENAME_CAPACITY - sizeof(SOURCE_EXTENSION)) return 0u;
            strcpy(destination + length, SOURCE_EXTENSION);
        }
    }
    if (!s64_publish_source_kind(destination)) return 0u;
    return 1u;
}

#else
static uint8_t filename_copy(char* destination, const char* filename, uint8_t mode,
    S64DocumentKind kind)
{
    /* Synchronous storage calls share this counter to keep cc65 stack/code fit. */
    static uint8_t length;
    uint8_t basename = 0u;
    uint8_t has_extension = 0u;
    char value;
#ifdef S64_DOCUMENT_8TML
    const char* extension = kind_extension(kind);
#else
    const char* extension = SOURCE_EXTENSION;
    (void)kind;
#endif

#ifndef S64_DOCUMENT_8TML
    /* Extensionless legacy files retain their exact filename. */
    if (mode == FILENAME_OPEN) mode = FILENAME_EXACT;
#endif
    length = 0u;
    if (destination == 0 || filename == 0 || filename[0] == '\0') return 0u;

    while ((value = filename[length]) != '\0') {
        if (length >= S64_LOCAL_FILENAME_CAPACITY - 1u
            || value == '\r' || value == '\n') {
            return 0u;
        }
        if (value == '/' || value == '\\' || value == ':') {
            if (length - basename == 2u && filename[basename] == '.'
                && filename[basename + 1u] == '.') return 0u;
            basename = length + 1u;
            has_extension = 0u;
        } else if (value == '.') {
            has_extension = 1u;
        }
        ++length;
    }

    if (length - basename == 2u && filename[basename] == '.'
        && filename[basename + 1u] == '.') return 0u;
    strcpy(destination, filename);
    if (basename == length) return 0u;
#ifdef S64_DOCUMENT_8TML
    if (filename[basename] == '.') return 0u;
#endif
    if (mode == FILENAME_SAVE_AS
#if !defined(S64_DOCUMENT_8TML) || defined(S64_STORAGE_READ_ONLY)
        || mode == FILENAME_OPEN
#endif
    ) {
        if (!has_extension) {
            uint8_t extension_length = (uint8_t)strlen(extension);
            if (length + extension_length >= S64_LOCAL_FILENAME_CAPACITY) return 0u;
            strcpy(destination + length, extension);
        }
    }
#ifdef S64_DOCUMENT_8TML
    length = (uint8_t)strlen(destination);
    if (mode == FILENAME_SAVE_AS && (native_suffix(destination, length, ".tmp")
        || native_suffix(destination, length, ".bak"))) return 0u;
    if (mode == FILENAME_SAVE_AS && recovery_name(destination)) return 0u;
#endif
    return 1u;
}

#endif

#ifdef S64_STORAGE_READ_ONLY
static void clear_document(S64LocalDocument* local)
{
    S64Buffer* body = local->document->body;
    s64_buffer_init(body);
    s64_document_init(local->document, body);
}

#else
static void clear_document_kind(S64LocalDocument* local, S64DocumentKind kind)
{
    S64Buffer* body = local->document->body;
    s64_buffer_init(body);
    s64_document_init_kind(local->document, body, kind);
}

#ifndef S64_LOCAL_STAGED_OPEN
static void clear_document(S64LocalDocument* local)
{
    clear_document_kind(local, S64_DOCUMENT_KIND_8TML);
}
#endif

#endif

/* Publisher only reads source; keep Editor write/recovery code out of its link. */
#ifndef S64_STORAGE_READ_ONLY
static uint8_t open_write_sink(S64LocalWriteSink* sink)
{
    if (sink->pending_path != 0) {
        sink->result = s64_dos_open_write(sink->dos, sink->pending_path);
        if (sink->result != S64_DOS_OK) return 0u;
        sink->pending_path = 0;
    }
    return 1u;
}

static uint8_t write_sink(const uint8_t* data, uint16_t length, void* context)
{
    S64LocalWriteSink* sink = (S64LocalWriteSink*)context;
    if (!open_write_sink(sink)) return 0u;
    sink->result = s64_dos_write(sink->dos, data, length);
    return sink->result == S64_DOS_OK;
}

#ifndef S64_DOCUMENT_8TML
static uint8_t default_metadata(S64Document* document, const char* filename)
{
    const char* base = filename;
    const char* cursor = filename;
    /* All lengths are bounded by the validated 33-byte source filename. */
    uint8_t base_length;
    uint8_t i;
    uint8_t slug_length = 0u;
    uint8_t separator = 0u;
    char title[S64_DOCUMENT_TITLE_CAPACITY];
    char slug[S64_DOCUMENT_SLUG_CAPACITY];
    char value;

    while (*cursor != '\0') {
        if (*cursor == '/' || *cursor == '\\' || *cursor == ':') base = cursor + 1;
        ++cursor;
    }

    base_length = (uint8_t)strlen(base);
    if (base_length > 4u && strcmp(base + base_length - 4u, ".s64") == 0) {
        base_length = (uint8_t)(base_length - 4u);
    }
    if (base_length == 0u || base_length >= S64_DOCUMENT_TITLE_CAPACITY) return 0u;

    memcpy(title, base, base_length);
    title[base_length] = '\0';

    for (i = 0u; i < base_length; ++i) {
        value = base[i];
        if (value >= 'A' && value <= 'Z') value = (char)(value - 'A' + 'a');

        if ((value >= 'a' && value <= 'z') || (value >= '0' && value <= '9')) {
            if (separator && slug_length != 0u) {
                if (slug_length >= S64_DOCUMENT_SLUG_CAPACITY - 1u) return 0u;
                slug[slug_length++] = '-';
            }
            separator = 0u;
            if (slug_length >= S64_DOCUMENT_SLUG_CAPACITY - 1u) return 0u;
            slug[slug_length++] = value;
        } else if (slug_length != 0u) {
            separator = 1u;
        }
    }

    if (slug_length == 0u) return 0u;
    slug[slug_length] = '\0';

    if (document->title[0] == '\0' && !s64_document_set_title(document, title)) return 0u;
    if (document->slug[0] == '\0' && !s64_document_set_slug(document, slug)) return 0u;
    return 1u;
}

#endif

static S64LocalResult write_document_file(
    S64LocalDocument* local,
    const S64Document* document,
    const char* filename,
    uint8_t overwrite
)
{
    S64DocumentResult document_result;
    S64LocalWriteSink sink;
    S64DosResult result;
    S64DosResult close_result;
    uint8_t exists;
    uint8_t collision;
    char temporary[S64_LOCAL_FILENAME_CAPACITY + 4u];
    char backup[S64_LOCAL_FILENAME_CAPACITY + 4u];

    result = s64_dos_file_exists(local->dos, filename, &exists);
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
    if (exists && !overwrite) return S64_LOCAL_EXISTS;

    strcpy(temporary, filename);
    strcat(temporary, ".tmp");
    strcpy(backup, filename);
    strcat(backup, ".bak");
    result = s64_dos_file_exists(local->dos, temporary, &collision);
    if (result == S64_DOS_OK && !collision) {
        result = s64_dos_file_exists(local->dos, backup, &collision);
    }
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
    /* Either file may be the only recoverable copy from an interrupted save. */
    if (collision) return S64_LOCAL_RECOVERY_CONFLICT;

    /* The codec validates before its first sink call. Open the temporary only
     * then, or after success for an empty document that never calls the sink. */
    sink.dos = local->dos;
    sink.pending_path = temporary;
    sink.result = S64_DOS_OK;
    document_result = s64_document_write_wire(document, write_sink, &sink);
    if (document_result == S64_DOCUMENT_OK && !open_write_sink(&sink)) {
        document_result = S64_DOCUMENT_SINK_ERROR;
    }
    if (sink.pending_path != 0) {
        if (document_result != S64_DOCUMENT_SINK_ERROR) return S64_LOCAL_INVALID_DOCUMENT;
        local->dos_result = sink.result;
        return S64_LOCAL_IO_ERROR;
    }
    close_result = s64_dos_close(local->dos);
    if (document_result != S64_DOCUMENT_OK || close_result != S64_DOS_OK) {
        local->dos_result = document_result != S64_DOCUMENT_OK
            ? sink.result
            : close_result;
        /* A lost close reply can leave a recoverable copy or an open handle. */
        if (close_result == S64_DOS_OK)
            (void)s64_dos_delete_file(local->dos, temporary);
        return document_result == S64_DOCUMENT_INVALID_METADATA
            ? S64_LOCAL_INVALID_DOCUMENT
            : S64_LOCAL_IO_ERROR;
    }

    if (exists) {
        result = s64_dos_rename_file(local->dos, filename, backup);
        if (result != S64_DOS_OK) {
            local->dos_result = result;
            return S64_LOCAL_IO_ERROR;
        }
    }

    result = s64_dos_rename_file(local->dos, temporary, filename);
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        /* Keep the completed source even if restoring the original also fails.
         * In that case the old source remains at <filename>.bak. */
        if (exists && s64_dos_rename_file(local->dos, backup, filename) != S64_DOS_OK)
            return S64_LOCAL_RESTORE_FAILED;
        return S64_LOCAL_IO_ERROR;
    }

    if (exists) {
        result = s64_dos_delete_file(local->dos, backup);
        if (result != S64_DOS_OK) {
            local->dos_result = result;
            return S64_LOCAL_SAVED_BACKUP;
        }
    }

    return S64_LOCAL_OK;
}

#endif

void s64_local_init(S64LocalDocument* local, S64Dos* dos, S64Document* document)
{
    if (local == 0) return;
    local->dos = dos;
    local->document = document;
    local->filename[0] = '\0';
    local->dos_result = S64_DOS_OK;
    local->document_replaced = 0u;
}

const char* s64_local_result_message(const S64LocalDocument* local, S64LocalResult result)
{
    switch (result) {
        case S64_LOCAL_OK: return "OK";
        case S64_LOCAL_INVALID_ARGUMENT: return "Invalid file request";
#ifndef S64_STORAGE_READ_ONLY
        case S64_LOCAL_SAVED_BACKUP: return "Saved; previous file in .bak";
        case S64_LOCAL_RESTORE_FAILED: return "Restore .bak or open new .tmp";
#endif
        case S64_LOCAL_DIRTY: return "Unsaved changes";
        case S64_LOCAL_NO_FILENAME: return "Use Save As first";
        case S64_LOCAL_EXISTS: return "File already exists";
        case S64_LOCAL_RECOVERY_CONFLICT: return "Recover .tmp/.bak first";
        case S64_LOCAL_INVALID_DOCUMENT: return "Invalid source";
        case S64_LOCAL_DOCUMENT_TOO_LARGE: return "Document too large";
        case S64_LOCAL_IO_ERROR:
        default:
            if (local == 0) return "File error";
            return s64_dos_result_message(local->dos_result);
    }
}

uint8_t s64_local_has_filename(const S64LocalDocument* local)
{
    return local != 0 && local->filename[0] != '\0';
}

uint8_t s64_local_document_replaced(const S64LocalDocument* local)
{
    return local != 0 && local->document_replaced;
}

#ifdef S64_STORAGE_READ_ONLY
S64LocalResult s64_local_new(S64LocalDocument* local, uint8_t discard_dirty)
{
    if (local == 0 || local->document == 0 || local->document->body == 0) {
        return S64_LOCAL_INVALID_ARGUMENT;
    }
    if (!discard_dirty) return S64_LOCAL_DIRTY;

    clear_document(local);
    local->filename[0] = '\0';
    local->document_replaced = 1u;
    return S64_LOCAL_OK;
}

#else
S64LocalResult s64_local_new_kind(
    S64LocalDocument* local, S64DocumentKind kind, uint8_t discard_dirty)
{
    if (local == 0 || local->document == 0 || local->document->body == 0) {
        return S64_LOCAL_INVALID_ARGUMENT;
    }
    if (!discard_dirty) return S64_LOCAL_DIRTY;
    if (kind < S64_DOCUMENT_KIND_8TML || kind > S64_DOCUMENT_KIND_TEXT)
        return S64_LOCAL_INVALID_ARGUMENT;

    clear_document_kind(local, kind);
    local->filename[0] = '\0';
    local->document_replaced = 1u;
    return S64_LOCAL_OK;
}

S64LocalResult s64_local_new(S64LocalDocument* local, uint8_t discard_dirty)
{
    return s64_local_new_kind(local, S64_DOCUMENT_KIND_8TML, discard_dirty);
}

#endif

static S64LocalResult read_open_document(S64LocalDocument* local, S64Document* loaded)
{
    S64DocumentWireReader reader;
    S64DosResult dos_result;
    S64DosResult close_result;
    S64DocumentResult document_result;
    uint16_t bytes_read;

    s64_document_wire_reader_init(&reader, loaded);
    do {
        bytes_read = 0u;
        dos_result = s64_dos_read(
            local->dos,
            S64_DOS_WRITE_CHUNK,
            s64_document_wire_reader_write,
            &reader,
            &bytes_read
        );
    } while (dos_result == S64_DOS_OK && bytes_read == S64_DOS_WRITE_CHUNK);

    close_result = s64_dos_close(local->dos);
    if (dos_result != S64_DOS_OK || close_result != S64_DOS_OK) {
        local->dos_result = dos_result != S64_DOS_OK ? dos_result : close_result;
#ifndef S64_LOCAL_STAGED_OPEN
        clear_document(local);
#endif
        return dos_result == S64_DOS_CONSUMER_ABORTED
            && reader.result == S64_DOCUMENT_SINK_ERROR
            ? S64_LOCAL_DOCUMENT_TOO_LARGE
            : (dos_result == S64_DOS_CONSUMER_ABORTED
                ? S64_LOCAL_INVALID_DOCUMENT
                : S64_LOCAL_IO_ERROR);
    }

    document_result = s64_document_wire_reader_finish(&reader);
    if (document_result != S64_DOCUMENT_OK) {
        return document_result == S64_DOCUMENT_SINK_ERROR
            ? S64_LOCAL_DOCUMENT_TOO_LARGE
            : S64_LOCAL_INVALID_DOCUMENT;
    }
    return S64_LOCAL_OK;
}

#ifdef S64_LOCAL_STAGED_OPEN
static S64LocalResult open_in_alternate_bank(S64LocalDocument* local, S64DocumentKind kind)
{
    S64Buffer* body = local->document->body;
    S64Buffer previous_buffer;
    unsigned char previous_bank = s64_buffer_document_bank;
    unsigned char previous_read_error = s64_buffer_read_error(body);
    S64Document staged;
    S64LocalResult result;

    previous_buffer = *body;
    staged = *local->document;
    /* Use the incoming bank directly after validation, without a copy-back. */
    s64_buffer_use_bank(previous_bank ^ S64_REU_DOCUMENT_ALTERNATE_BANK);
    staged.kind = kind;
    result = read_open_document(local, &staged);
    if (result == S64_LOCAL_OK) {
        *local->document = staged;
        local->document_replaced = 1u;
    } else {
        *body = previous_buffer;
        s64_buffer_use_bank(previous_bank);
        s64_buffer_read_failed = previous_read_error;
    }
    return result;
}
#endif

S64LocalResult s64_local_open(
    S64LocalDocument* local,
    const char* filename,
    uint8_t discard_dirty
)
{
    S64DosResult dos_result;
    S64LocalResult result;
    char checked_filename[S64_LOCAL_FILENAME_CAPACITY];

    /* Keep the shared guard body outside preprocessor alternatives so raw-source
     * overlay entry discovery does not lose subsequent public functions. */
    if (local == 0 || local->dos == 0 || local->document == 0
        || local->document->body == 0
#ifdef S64_STORAGE_READ_ONLY
        || !filename_copy(checked_filename, filename, FILENAME_OPEN))
#else
        || !filename_copy(checked_filename, filename, FILENAME_OPEN,
            S64_DOCUMENT_KIND_8TML))
#endif
    {
        return S64_LOCAL_INVALID_ARGUMENT;
    }
    if (!discard_dirty) return S64_LOCAL_DIRTY;

    local->document_replaced = 0u;
#if defined(S64_DOCUMENT_8TML) && !defined(S64_STORAGE_READ_ONLY)
    dos_result = recovery_name(checked_filename)
        ? select_recovery_dir(local->dos)
        : select_source_dir(local->dos, 0u);
    if (dos_result != S64_DOS_OK) {
        local->dos_result = dos_result;
        return S64_LOCAL_IO_ERROR;
    }
#endif

    dos_result = s64_dos_open_read(local->dos, checked_filename);
    if (dos_result != S64_DOS_OK) {
        local->dos_result = dos_result;
        return S64_LOCAL_IO_ERROR;
    }

#ifdef S64_LOCAL_STAGED_OPEN
    result = open_in_alternate_bank(local, filename_kind(checked_filename));
#else
#if defined(S64_DOCUMENT_8TML) && !defined(S64_STORAGE_READ_ONLY)
    local->document->kind = filename_kind(checked_filename);
#endif
#ifdef S64_STORAGE_READ_ONLY
    local->document->kind = (S64DocumentKind)s64_publish_source_kind(checked_filename);
#endif
    local->document_replaced = 1u;
    result = read_open_document(local, local->document);
    if (result != S64_LOCAL_OK) local->filename[0] = '\0';
#endif
    if (result == S64_LOCAL_OK) strcpy(local->filename, checked_filename);
    return result;
}

#ifndef S64_STORAGE_READ_ONLY
static S64LocalResult save_named(
    S64LocalDocument* local,
    const char* filename,
    uint8_t overwrite,
    uint8_t add_extension
)
{
    S64LocalResult result;
    S64DosResult dos_result;
    uint8_t exists;
    char checked_filename[S64_LOCAL_FILENAME_CAPACITY];
#ifdef S64_DOCUMENT_8TML
    S64DocumentKind previous_kind;
#endif

    if (local == 0 || local->dos == 0 || local->document == 0
        || local->document->body == 0
        || !filename_copy(checked_filename, filename, add_extension,
            local->document->kind)) {
        return S64_LOCAL_INVALID_ARGUMENT;
    }
#ifdef S64_DOCUMENT_8TML
    if (recovery_name(checked_filename)) return S64_LOCAL_INVALID_ARGUMENT;
    if (add_extension == FILENAME_SAVE_AS) {
        uint8_t length = (uint8_t)strlen(checked_filename);
        /* New names stay inside docs/; never target package assets/volumes. */
        if (checked_filename[0] == '/' || strchr(checked_filename, ':')
            || strchr(checked_filename, '\\')
            || native_suffix(checked_filename, length, ".prg")
            || native_suffix(checked_filename, length, ".bin")
            || native_suffix(checked_filename, length, ".mnf"))
            return S64_LOCAL_INVALID_ARGUMENT;
    }
    if (add_extension == FILENAME_EXACT) {
        uint8_t length = (uint8_t)strlen(checked_filename);
        /* A recovered .tmp/.bak must be saved under a proper new name. */
        if (native_suffix(checked_filename, length, ".tmp")
            || native_suffix(checked_filename, length, ".bak"))
            return S64_LOCAL_NO_FILENAME;
    }
    previous_kind = local->document->kind;
#else
    if (strcmp(checked_filename, S64_LOCAL_RECOVERY_FILENAME) == 0)
        return S64_LOCAL_INVALID_ARGUMENT;
#endif

#ifdef S64_DOCUMENT_8TML
    dos_result = select_source_dir(local->dos, 1u);
    if (dos_result != S64_DOS_OK) {
        local->dos_result = dos_result;
        return S64_LOCAL_IO_ERROR;
    }
#endif
    dos_result = s64_dos_file_exists(local->dos, checked_filename, &exists);
    if (dos_result != S64_DOS_OK) {
        local->dos_result = dos_result;
        return S64_LOCAL_IO_ERROR;
    }
    if (exists && !overwrite) {
        return S64_LOCAL_EXISTS;
    }

#ifndef S64_DOCUMENT_8TML
    if (!default_metadata(local->document, checked_filename)) {
        return S64_LOCAL_INVALID_DOCUMENT;
    }
#endif

#ifdef S64_DOCUMENT_8TML
    local->document->kind = filename_kind(checked_filename);
#endif
    result = write_document_file(local, local->document, checked_filename, overwrite);
    if (result == S64_LOCAL_OK || result == S64_LOCAL_SAVED_BACKUP) {
        strcpy(local->filename, checked_filename);
#ifdef S64_DOCUMENT_8TML
    } else {
        local->document->kind = previous_kind;
#endif
    }
    return result;
}

S64LocalResult s64_local_save(S64LocalDocument* local)
{
    if (!s64_local_has_filename(local)) return S64_LOCAL_NO_FILENAME;
    /* Preserve the identity of explicitly opened sources, including recovery. */
    return save_named(local, local->filename, 1u, 0u);
}

S64LocalResult s64_local_save_as(
    S64LocalDocument* local,
    const char* filename,
    uint8_t overwrite
)
{
    return save_named(local, filename, overwrite, 1u);
}

S64LocalResult s64_local_recovery_exists(
    S64LocalDocument* local,
    uint8_t* exists
)
{
    S64DosResult result;

    if (local == 0 || local->dos == 0 || exists == 0) {
        return S64_LOCAL_INVALID_ARGUMENT;
    }

#ifdef S64_DOCUMENT_8TML
    result = select_recovery_dir(local->dos);
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
#endif
#ifdef S64_DOCUMENT_8TML
    {
        const char* name;
        S64LocalResult found = find_recovery(local, &name);
        if (found != S64_LOCAL_OK) return found;
        *exists = name != 0;
    }
#else
    result = s64_dos_file_exists(
        local->dos,
        S64_LOCAL_RECOVERY_FILENAME,
        exists
    );
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
#endif
    return S64_LOCAL_OK;
}

S64LocalResult s64_local_save_recovery(S64LocalDocument* local)
{
#ifndef S64_DOCUMENT_8TML
    S64Document recovery;
#endif
    const char* name = S64_LOCAL_RECOVERY_FILENAME;
#ifdef S64_DOCUMENT_8TML
    const char* existing;
    S64LocalResult found;
#endif

    if (local == 0 || local->dos == 0 || local->document == 0
        || local->document->body == 0) {
        return S64_LOCAL_INVALID_ARGUMENT;
    }

#ifndef S64_DOCUMENT_8TML
    recovery = *local->document;
    if (!s64_document_slug_valid(recovery.slug)) {
        strcpy(recovery.slug, "recovered-draft");
    }
    if (recovery.title[0] == '\0') {
        strcpy(recovery.title, "Recovered Draft");
    }
#endif

#ifdef S64_DOCUMENT_8TML
    {
        S64DosResult result = select_recovery_dir(local->dos);
        if (result != S64_DOS_OK) {
            local->dos_result = result;
            return S64_LOCAL_IO_ERROR;
        }
    }
    name = recovery_filename(local->document->kind);
    found = find_recovery(local, &existing);
    if (found != S64_LOCAL_OK) return found;
    if (existing != 0 && strcmp(existing, name) != 0)
        return S64_LOCAL_RECOVERY_CONFLICT;
    return write_document_file(local, local->document, name, 1u);
#else
    return write_document_file(local, &recovery, name, 1u);
#endif
}

S64LocalResult s64_local_open_recovery(S64LocalDocument* local)
{
    S64LocalResult result;
#ifdef S64_DOCUMENT_8TML
    const char* name;
    S64DosResult dos_result;
    if (local == 0 || local->dos == 0) return S64_LOCAL_INVALID_ARGUMENT;
    dos_result = select_recovery_dir(local->dos);
    if (dos_result != S64_DOS_OK) {
        local->dos_result = dos_result;
        return S64_LOCAL_IO_ERROR;
    }
    result = find_recovery(local, &name);
    if (result != S64_LOCAL_OK) return result;
    if (name == 0) return S64_LOCAL_NO_FILENAME;
#else
    const char* name = S64_LOCAL_RECOVERY_FILENAME;
#endif
    result = s64_local_open(local, name, 1u);
    if (result == S64_LOCAL_OK) {
        local->filename[0] = '\0';
        if (strcmp(local->document->slug, "recovered-draft") == 0
            && strcmp(local->document->title, "Recovered Draft") == 0) {
            local->document->slug[0] = '\0';
            local->document->title[0] = '\0';
        }
    }
    return result;
}

S64LocalResult s64_local_delete_recovery(S64LocalDocument* local)
{
    S64DosResult result;
#ifndef S64_DOCUMENT_8TML
    uint8_t exists;
#endif

    if (local == 0 || local->dos == 0) {
        return S64_LOCAL_INVALID_ARGUMENT;
    }
    /* An edit may discover the fault during its final position/redraw scan. */
    if (s64_buffer_read_error(local->document->body)) return S64_LOCAL_INVALID_DOCUMENT;

#ifdef S64_DOCUMENT_8TML
    result = select_recovery_dir(local->dos);
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
#endif
#ifdef S64_DOCUMENT_8TML
    {
        const char* name;
        S64LocalResult found = find_recovery(local, &name);
        if (found != S64_LOCAL_OK) return found;
        if (name == 0) return S64_LOCAL_OK;
        result = s64_dos_delete_file(local->dos, name);
    }
#else
    result = s64_dos_file_exists(local->dos, S64_LOCAL_RECOVERY_FILENAME, &exists);
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
    if (!exists) return S64_LOCAL_OK;
    result = s64_dos_delete_file(local->dos, S64_LOCAL_RECOVERY_FILENAME);
#endif
    if (result != S64_DOS_OK) {
        local->dos_result = result;
        return S64_LOCAL_IO_ERROR;
    }
    return S64_LOCAL_OK;
}

#endif
