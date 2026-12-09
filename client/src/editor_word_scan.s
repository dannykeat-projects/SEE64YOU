.setcpu "6502"
.export _s64_editor_word_scan
.import _s64_editor_scan
.importzp tmp1, tmp2

.ifdef S64_MODEL_OVERLAY
.segment "MODEL_CODE"
.else
.segment "CODE"
.endif

; Fastcall: A counts the loaded bytes, X holds the expected word bit
; in bit 0 and the reverse flag in bit 1. Return the cursor offset from
; the start of the block, or the far edge (count forward, zero backward)
; when all bytes match. The caller leaves one spare byte after the block.
_s64_editor_word_scan:
    sta tmp1
    ldy #0
    cpx #1
    beq forward_letters
    cpx #2
    bcc scan
    ldy tmp1
    dey
scan:
    lda _s64_editor_scan,y
    cmp #$a4                    ; PETSCII underscore
    beq word
    cmp #$30
    bcc nonword
    cmp #$3a
    bcc classified              ; carry clear for digits
    and #$7f                    ; fold PETSCII letter case
    sbc #$41                    ; CMP set carry for the letter test
    cmp #26
    bcs classified
word:
    clc
classified:
    txa
    sbc #0                      ; subtract one for word bytes, clear mode bit 0 on a match
    lsr a
    bcs mismatch
    bne backward                ; shifted mode retains only the direction
    iny
    cpy tmp1
    bne scan
matched:
    ldy tmp1
return_offset:
    tya
    ldx #0                      ; cc65 promotes an unsigned byte return
    rts
backward:
    tya
    beq return_offset
    dey
    jmp scan
mismatch:
    cpx #2
    bcc return_offset
    iny
    bne return_offset

nonword:
    sec
    bcs classified

; Check the first letter once, then compare an identical prefix directly.
; The zero terminator always differs from a letter. On the first different
; byte, return to checking individual letters before the full classifier.
forward_letters:
    ldy tmp1
    lda #0
    sta _s64_editor_scan,y
    tay
    lda _s64_editor_scan
    sta tmp2
    and #$7f
    sbc #$41                    ; the entry comparison with mode 1 set carry
    cmp #26
    bcs scan
    lda tmp2
    cmp _s64_editor_scan+1
    bne alternating_letters
same_letter:
    iny
    cmp _s64_editor_scan,y
    bne different_letter
    iny
    cmp _s64_editor_scan,y
    beq same_letter
different_letter:
    clc
next_letters:
; A matching CMP clears carry, so ADC subtracts $41 modulo 256.
.repeat 4, offset
    lda _s64_editor_scan+offset,y
    and #$7f
    adc #$bf
    cmp #26
    bcs .ident(.sprintf("stopped_%d", offset))
.endrepeat
    tya
    adc #4
    tay
    bne next_letters            ; the terminator prevents Y from wrapping
stopped_3:
    iny
stopped_2:
    iny
stopped_1:
    iny
stopped_0:
    jmp scan                    ; digits, underscore, separators and terminator

; Accept the two letters once and compare subsequent pairs directly.
; A different byte resumes the ordinary letter scan at that byte.
alternating_letters:
    lda _s64_editor_scan+1
    tax
    and #$7f
    clc
    adc #$bf
    cmp #26
    bcs pair_done
next_pair:
    lda tmp2
    cmp _s64_editor_scan,y
    bne pair_done
    txa
    cmp _s64_editor_scan+1,y
    bne pair_at_one
    lda tmp2
    cmp _s64_editor_scan+2,y
    bne pair_at_two
    txa
    cmp _s64_editor_scan+3,y
    bne pair_at_three
    lda tmp2
    cmp _s64_editor_scan+4,y
    bne pair_at_four
    txa
    cmp _s64_editor_scan+5,y
    bne pair_at_five
    tya
    adc #5                      ; a matching CMP set carry
    tay
    bne next_pair
pair_at_five:
    iny
pair_at_four:
    iny
pair_at_three:
    iny
pair_at_two:
    iny
pair_at_one:
    iny
pair_done:
    ldx #1
    bne different_letter
