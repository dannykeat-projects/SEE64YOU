#include "local_document_fixture.h"

int main(void)
{
    static const char opened_wire[] =
        "SEE64YOU/1\nType: post\nSlug: opened\nTitle: Opened\n"
        "Status: draft\nDate: \nOrder: 0\n\nOpened body";
    S64Dos dos;
    S64Buffer body;
    S64Document document;
    S64LocalDocument local;
    S64LocalResult result;
    unsigned int saved_length;
    unsigned long saved_checksum;
    unsigned char recovery_exists;

    s64_dos_init(&dos, mock_execute, S64_DOS_TARGET_PRIMARY);
    s64_buffer_init(&body);
    s64_document_init(&document, &body);
    s64_local_init(&local, &dos, &document);

    set_file("opened.s64", opened_wire);
    result = s64_local_open(&local, "opened.s64", 1u);
    require(result == S64_LOCAL_OK, "open succeeds");
    require(strcmp(local.filename, "opened.s64") == 0, "open remembers filename");
    require(document.type == S64_DOCUMENT_POST, "open metadata");
    require_body(&body, "Opened body", "open streams exact body");
    require(close_count == 1u, "open closes file");

    require(
        s64_local_open(&local, "missing.s64", 1u) == S64_LOCAL_IO_ERROR,
        "missing open maps to file error"
    );
    require(!s64_local_document_replaced(&local), "pre-open failure reports no replacement");
    require_body(&body, "Opened body", "failed pre-open preserves document");

    set_file("broken.s64", "SEE64YOU/1\nType: post\n\npartial");
    result = s64_local_open(&local, "broken.s64", 1u);
    require(result == S64_LOCAL_INVALID_DOCUMENT, "invalid wire rejected");
    require(s64_local_document_replaced(&local), "parsed failure reports cleared document");
    require(s64_buffer_length(&body) == 0u, "failed parsed open clears partial body");
    require(!s64_local_has_filename(&local), "failed parsed open clears identity");

    s64_buffer_init(&body);
    s64_document_init(&document, &body);
    insert_text(&body, "New local body");
    file_exists = 0u;
    result = s64_local_save_as(&local, "My Note", 0u);
    require(result == S64_LOCAL_OK, "extensionless save as succeeds");
    require(strcmp(local.filename, "My Note.s64") == 0, "save as remembers filename");
    require(strcmp(document.title, "My Note") == 0, "save as derives title");
    require(strcmp(document.slug, "my-note") == 0, "save as derives slug");
    require(file_exists && file_length >= sizeof("SEE64YOU/1\n") - 1u
        && memcmp(file_data, "SEE64YOU/1\n", sizeof("SEE64YOU/1\n") - 1u) == 0,
        "save writes canonical wire header");
    require(file_length >= strlen("New local body")
        && memcmp(file_data + file_length - strlen("New local body"),
            "New local body", strlen("New local body")) == 0,
        "save writes exact body");

    document.title[0] = '\0';
    document.slug[0] = '\0';
    result = s64_local_save_as(&local, "My Note", 0u);
    require(result == S64_LOCAL_EXISTS, "extensionless save as detects suffixed collision");
    require(!temporary_exists, "overwrite refusal creates no temp file");
    require(document.title[0] == '\0' && document.slug[0] == '\0',
        "overwrite refusal does not mutate metadata");
    require(s64_document_set_title(&document, "My Note"), "restore save title fixture");
    require(s64_document_set_slug(&document, "my-note"), "restore save slug fixture");

    insert_text(&body, " updated");
    result = s64_local_save(&local);
    require(result == S64_LOCAL_OK, "save updates current file");
    require(file_exists && !temporary_exists, "save replaces through temp file");

    saved_length = file_length;
    saved_checksum = file_checksum();
    fail_write = 1u;
    insert_text(&body, " failed");
    result = s64_local_save(&local);
    require(result == S64_LOCAL_IO_ERROR, "write failure reported");
    require(!temporary_exists, "write failure removes temp file");
    require(file_length == saved_length && file_checksum() == saved_checksum,
        "write failure preserves old file");
    fail_write = 0u;

    /* A new-only download must still refuse a destination that appears after
     * the first existence check, before the writer starts. */
    file_exists = 0u;
    stat_count = 0u;
    appear_on_second_stat = 1u;
    result = s64_local_save_as(&local, "My Note", 0u);
    require(result == S64_LOCAL_EXISTS, "second stat preserves suffixed new-only save policy");
    require(file_exists && !temporary_exists && file_checksum() == saved_checksum,
        "late overwrite refusal preserves existing bytes without temp output");
    appear_on_second_stat = 0u;

    fail_rename = 1u;
    result = s64_local_save(&local);
    require(result == S64_LOCAL_IO_ERROR, "replacement rename failure reported");
    require(temporary_exists && open_mode == 0u,
        "rename failure retains completed source with its handle closed");
    /* Reopen the retained ordinary file, rather than checking only mock flags. */
    require(file_exists && file_length == saved_length && file_checksum() == saved_checksum,
        "failed replacement restores byte-exact original");
    fail_rename = 0u;
    strcpy(file_name, temporary_name);
    memcpy(file_data, temporary_data, temporary_length);
    file_length = temporary_length;
    file_exists = 1u;
    temporary_exists = 0u;
    result = s64_local_open(&local, file_name, 1u);
    require(result == S64_LOCAL_OK, "retained temp is a valid canonical document");
    require_body(&body, "New local body updated failed", "retained temp has exact latest source");

    require(s64_local_new(&local, 0u) == S64_LOCAL_DIRTY, "new requires discard approval");
    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "approved new succeeds");
    require(s64_buffer_length(&body) == 0u && !s64_local_has_filename(&local),
        "new clears document and identity");

    insert_text(&body, "Unsaved recovery body");
    require(document.title[0] == '\0' && document.slug[0] == '\0',
        "unsaved recovery fixture has no metadata");
    result = s64_local_save_recovery(&local);
    require(result == S64_LOCAL_OK, "recovery snapshot saves");
    require(!s64_local_has_filename(&local), "recovery save does not claim a filename");
    require(document.title[0] == '\0' && document.slug[0] == '\0',
        "recovery save does not mutate live metadata");
    require(file_exists && strcmp(file_name, S64_LOCAL_RECOVERY_FILENAME) == 0,
        "recovery uses fixed filename");

    recovery_exists = 0u;
    require(
        s64_local_recovery_exists(&local, &recovery_exists) == S64_LOCAL_OK
            && recovery_exists,
        "recovery snapshot is discoverable"
    );

    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "clear before recovery open");
    result = s64_local_open_recovery(&local);
    require(result == S64_LOCAL_OK, "recovery snapshot opens");
    require_body(&body, "Unsaved recovery body", "recovery restores exact body");
    require(!s64_local_has_filename(&local), "recovered document requires explicit save");
    require(document.title[0] == '\0' && document.slug[0] == '\0',
        "recovery removes synthetic metadata from unsaved document");

    require(s64_local_delete_recovery(&local) == S64_LOCAL_OK,
        "recovery snapshot deletes");
    recovery_exists = 1u;
    require(
        s64_local_recovery_exists(&local, &recovery_exists) == S64_LOCAL_OK
            && !recovery_exists,
        "deleted recovery no longer exists"
    );

    require(
        s64_local_save_as(&local, S64_LOCAL_RECOVERY_FILENAME, 1u)
            == S64_LOCAL_INVALID_ARGUMENT,
        "normal save cannot overwrite reserved recovery file"
    );

    /* Ordinary Save must preserve explicitly opened legacy extensionless files. */
    set_file("legacy", opened_wire);
    result = s64_local_open(&local, "legacy", 1u);
    require(result == S64_LOCAL_OK, "legacy source opens without extension");
    insert_text(&body, " updated");
    result = s64_local_save(&local);
    require(result == S64_LOCAL_OK, "legacy source saves");
    require(strcmp(local.filename, "legacy") == 0
        && strcmp(file_name, "legacy") == 0, "Save keeps legacy origin");

    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "reset for path save");
    insert_text(&body, "Path body");
    file_exists = 0u;
    result = s64_local_save_as(&local, "archive.v1/New Page", 0u);
    require(result == S64_LOCAL_OK, "path basename gets extension");
    require(strcmp(local.filename, "archive.v1/New Page.s64") == 0
        && strcmp(file_name, "archive.v1/New Page.s64") == 0,
        "parent directory dot does not block extension");

    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "reset for explicit extension");
    insert_text(&body, "Uppercase body");
    file_exists = 0u;
    result = s64_local_save_as(&local, "UPPER.S64", 0u);
    require(result == S64_LOCAL_OK && strcmp(file_name, "UPPER.S64") == 0,
        "explicit uppercase .S64 not duplicated");

    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "reset for other extension");
    insert_text(&body, "Other extension body");
    file_exists = 0u;
    result = s64_local_save_as(&local, "other.txt", 0u);
    require(result == S64_LOCAL_OK && strcmp(file_name, "other.txt") == 0,
        "explicit other extension preserved");

    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "reset for capacity boundary");
    insert_text(&body, "Boundary body");
    file_exists = 0u;
    result = s64_local_save_as(&local, "12345678901234567890123456789", 0u);
    require(result == S64_LOCAL_OK
        && strlen(file_name) == S64_LOCAL_FILENAME_CAPACITY - 1u,
        "extension fits exact filename capacity");

    require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "reset for long filename refusal");
    insert_text(&body, "Long name body");
    file_exists = 0u;
    result = s64_local_save_as(&local, "123456789012345678901234567890", 0u);
    require(result == S64_LOCAL_INVALID_ARGUMENT
        && !file_exists && !temporary_exists && !s64_local_has_filename(&local),
        "extension overflow refused before filesystem writes");

    {
        static const char* invalid_names[] = {
            "", "archive.v1/", "disk:", "dir\\", "bad\nname", "bad\rname"
        };
        static const char* path_names[] = { "/sd/New", "disk:New", "dir\\New" };
        static const char* completed_paths[] = {
            "/sd/New.s64", "disk:New.s64", "dir\\New.s64"
        };
        char oversized[300];
        unsigned int index;

        for (index = 0u; index < sizeof(invalid_names) / sizeof(invalid_names[0]); ++index) {
            result = s64_local_save_as(&local, invalid_names[index], 0u);
            require(result == S64_LOCAL_INVALID_ARGUMENT
                && !file_exists && !temporary_exists && !s64_local_has_filename(&local),
                "empty basename or line break refused before filesystem writes");
        }
        memset(oversized, 'x', sizeof(oversized) - 1u);
        oversized[sizeof(oversized) - 1u] = '\0';
        result = s64_local_save_as(&local, oversized, 0u);
        require(result == S64_LOCAL_INVALID_ARGUMENT
            && !file_exists && !temporary_exists && !s64_local_has_filename(&local),
            "oversized filename rejected before byte counter can wrap");

        for (index = 0u; index < sizeof(path_names) / sizeof(path_names[0]); ++index) {
            require(s64_local_new(&local, 1u) == S64_LOCAL_OK, "reset for path separators");
            insert_text(&body, "Path separators body");
            file_exists = 0u;
            result = s64_local_save_as(&local, path_names[index], 0u);
            require(result == S64_LOCAL_OK && strcmp(file_name, completed_paths[index]) == 0,
                "explicit path preserved while completing basename");
            result = s64_local_open(&local, completed_paths[index], 1u);
            require(result == S64_LOCAL_OK, "completed path reopens canonical source");
            require_body(&body, "Path separators body", "completed path preserves exact body");
        }
    }

    puts("local document tests passed");
    return 0;
}
