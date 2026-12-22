;
; Fast status-number updates for the C64 editor.
; Values are written directly to the default C64 screen RAM so normal
; append typing does not disturb the conio cursor or invoke printf.
;

        .export _s64_ui_status_line_fast
        .export _s64_ui_status_column_fast
        .export _s64_ui_status_dirty_fast, _s64_wrap_shift_rows
        .export _s64_ui_body_row_fast
        .export _s64_ui_next_bold
        .import _s64_wrap_rows
        .import popa, popax

        .importzp ptr1, ptr2
        .include "c64.inc"

STATUS_BASE     = $07C0
STATUS_LINE     = STATUS_BASE + 3
STATUS_COLUMN   = STATUS_BASE + 13
STATUS_DIRTY    = STATUS_BASE + 22
REVERSE_ZERO    = $B0
REVERSE_SPACE   = $A0

.code

; __fastcall__: unsigned int arrives in A/X.
_s64_ui_status_line_fast:
        sta     ptr1
        stx     ptr1+1
        lda     #<STATUS_LINE
        sta     ptr2
        lda     #>STATUS_LINE
        sta     ptr2+1
        jmp     format5

; __fastcall__: unsigned int arrives in A/X.
_s64_ui_status_column_fast:
        sta     ptr1
        stx     ptr1+1
        lda     #<STATUS_COLUMN
        sta     ptr2
        lda     #>STATUS_COLUMN
        sta     ptr2+1

; Render a five-digit unsigned position, including the 61,441 EOF cursor.
format5:
        ldy     #0
digit:
        ldx     #0
subtract:
        lda     ptr1
        sec
        sbc     divisor_lo,y
        pha
        lda     ptr1+1
        sbc     divisor_hi,y
        bcc     digit_done
        sta     ptr1+1
        pla
        sta     ptr1
        inx
        bne     subtract
digit_done:
        pla
        txa
        ora     #REVERSE_ZERO
        sta     (ptr2),y
        iny
        cpy     #4
        bne     digit

        lda     ptr1
        ora     #REVERSE_ZERO
        sta     (ptr2),y
        rts

divisor_lo:
        .lobytes 10000, 1000, 100, 10
divisor_hi:
        .hibytes 10000, 1000, 100, 10

; The dirty flag is fixed-width in the status line: " MOD".
_s64_ui_status_dirty_fast:
        lda     #REVERSE_SPACE
        sta     STATUS_DIRTY
        lda     #$CD            ; reverse M (screen code 13)
        sta     STATUS_DIRTY+1
        lda     #$CF            ; reverse O (screen code 15)
        sta     STATUS_DIRTY+2
        lda     #$C4            ; reverse D (screen code 4)
        sta     STATUS_DIRTY+3
        rts

; Scroll retained starts left by one entry, through new row 19.
_s64_wrap_shift_rows:
        ldx     #0
@next:
        lda     _s64_wrap_rows+2,x
        sta     _s64_wrap_rows,x
        inx
        cpx     #38
        bne     @next
        rts

; Draw 40 unselected body cells at the row already selected by gotoxy.
; Body rows contain padded PETSCII and exclude line delimiters. Match
; cc65's printable-to-screen mapping, leaving cursor placement to the UI.
_s64_ui_body_row_fast:
        sta     ptr1
        stx     ptr1+1
        ldx     CHARCOLOR
        ldy     #0
@next:
        lda     (ptr1),y
        bmi     @high
        cmp     #$60
        bcs     @graphics
        and     #$3f
        bpl     @put
@graphics:
        and     #$df
        bpl     @put
@high:
        and     #$7f
        cmp     #$7f            ; PETSCII $ff (pi) after masking bit 7
        bne     @uppercase
        lda     #$5e
@uppercase:
        ora     #$40
@put:
        sta     (SCREEN_PTR),y
        txa
        sta     (CRAM_PTR),y
        iny
        cpy     #40
        bne     @next
        rts

; Find a pair of asterisks in cells[start..limit], with limit the last
; readable cell. Return the first asterisk's index, or limit on a miss.
_s64_ui_next_bold:
        pha                     ; limit arrives in A
        jsr     popa
        pha                     ; start
        jsr     popax
        sta     ptr1
        stx     ptr1+1
        pla
        tay
        pla
        tax
        stx     ptr2
@scan:
        cpy     ptr2
        bcs     @miss
        lda     (ptr1),y
        iny
        cmp     #'*'
        bne     @scan
        lda     (ptr1),y
        cmp     #'*'
        bne     @scan
        dey
        tya
        rts
@miss:
        txa
        rts
