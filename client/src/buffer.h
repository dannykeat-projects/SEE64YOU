#ifndef SEE64YOU_BUFFER_H
#define SEE64YOU_BUFFER_H

#include <stddef.h>

#ifdef S64_REU_BUFFER
#include "platform/reu_layout.h"
#define S64_BUFFER_CAPACITY S64_REU_DOCUMENT_CAPACITY

#ifdef S64_INDEPENDENT_EDITOR
#define S64_REU_EDITOR_SCAN_CHUNK 224u
#define S64_REU_EDITOR_SCAN_OVERLAP 31u
extern unsigned char s64_editor_scan[S64_REU_EDITOR_SCAN_CHUNK + S64_REU_EDITOR_SCAN_OVERLAP];
extern unsigned char s64_buffer_document_bank;
void s64_buffer_use_bank(unsigned char bank);
#endif

typedef struct {
    unsigned int gap_start;
    unsigned int gap_end;
    unsigned int cursor;
} S64Buffer;
#else
#define S64_BUFFER_CAPACITY 4096u

typedef struct {
    unsigned char data[S64_BUFFER_CAPACITY];
    unsigned int gap_start;
    unsigned int gap_end;
} S64Buffer;
#endif

void s64_buffer_init(S64Buffer* buffer);
unsigned int s64_buffer_length(const S64Buffer* buffer);
unsigned int s64_buffer_cursor(const S64Buffer* buffer);
unsigned int s64_buffer_free(const S64Buffer* buffer);
/* Sticky document-read failure; initializing the REU document clears it.
 * Character/search fallback values must not authorize edits or serialization. */
#ifdef S64_REU_BUFFER
/* All REU buffer descriptors address the currently selected document bank. */
extern unsigned char s64_buffer_read_failed;
#define s64_buffer_read_error(buffer) s64_buffer_read_failed
#else
#define s64_buffer_read_error(buffer) 0u
#endif
unsigned char s64_buffer_char_at(const S64Buffer* buffer, unsigned int index);
unsigned int s64_buffer_read(const S64Buffer* buffer, unsigned int start, unsigned char* output, unsigned int capacity);
unsigned int s64_buffer_find_byte(const S64Buffer* buffer, unsigned int start, unsigned char value);
int s64_buffer_move_cursor(S64Buffer* buffer, unsigned int position);
int s64_buffer_insert(S64Buffer* buffer, unsigned char value);
int s64_buffer_replace_with_byte(
    S64Buffer* buffer, unsigned int start, unsigned int end, unsigned char value
);
/* Stream loading only: append at an EOF cursor/gap, without moving existing text. */
int s64_buffer_append(S64Buffer* buffer, const unsigned char* data, unsigned int length);
#if !defined(S64_REU_BUFFER) || !defined(S64_STORAGE_READ_ONLY)
int s64_buffer_insert_bytes(S64Buffer* buffer, const unsigned char* data, unsigned int length);
#endif
#if defined(S64_REU_BUFFER) && !defined(S64_STORAGE_READ_ONLY)
/* Replace bytes at the cursor and advance it without moving the gap. */
int s64_buffer_overwrite_bytes(S64Buffer* buffer, const unsigned char* data, unsigned int length);
/* Replace a logical range with batch bytes that never alias the scan buffer. */
int s64_buffer_replace_bytes(
    S64Buffer* buffer,
    unsigned int start,
    unsigned int end,
    const unsigned char* data,
    unsigned int length
);
#endif
#if defined(S64_REU_BUFFER) && defined(S64_INDEPENDENT_EDITOR)
unsigned int s64_buffer_line_start(const S64Buffer* buffer, unsigned int position);
/* Move the gap before a caller stages input in the shared scan buffer. */
int s64_buffer_prepare_insert(S64Buffer* buffer);
#endif
int s64_buffer_backspace(S64Buffer* buffer);
int s64_buffer_delete(S64Buffer* buffer);
int s64_buffer_delete_range(S64Buffer* buffer, unsigned int start, unsigned int end);

#endif
