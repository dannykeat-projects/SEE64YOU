.setcpu "6502"
.export _s64_wrap_width
.import popax
.importzp ptr1, tmp1, tmp2

.ifdef S64_MODEL_OVERLAY
.segment "MODEL_CODE"
.else
.segment "CODE"
.endif

; Fastcall: A is the available byte count. The row pointer is on the C stack.
; Y is the current column and X retains the column after the last space.
_s64_wrap_width:
    pha
    jsr popax
    sta ptr1
    stx ptr1+1
    pla
    sta tmp2
    cmp #41
    bcc width_ready
    lda #40
width_ready:
    sta tmp1
    ldx #0
    ldy #0
scan:
    cpy tmp1
    beq lookahead
    lda (ptr1),y
    cmp #$0d                    ; native editor newline
    beq column
    iny
    cmp #$20
    bne scan
    tya
    tax
    jmp scan
lookahead:
    cpy tmp2
    beq column
    lda (ptr1),y
    cmp #$0d
    beq column
    cmp #$20
    beq column
    txa
    bne result
column:
    tya
result:
    ldx #0
    rts
