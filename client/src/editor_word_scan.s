.setcpu "6502"
.export _s64_editor_word_scan
.import _s64_editor_scan
.importzp tmp1

.ifdef S64_MODEL_OVERLAY
.segment "MODEL_CODE"
.else
.segment "CODE"
.endif

; Fastcall: A counts the loaded bytes, X holds the expected word bit
; in bit 0 and the reverse flag in bit 1. Return the first mismatch
; index, or the input count when all bytes match.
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
    adc #1                      ; bit 0 differs when carry disagrees
    lsr a
    bcs mismatch
    cpx #2
    bcs backward
    iny
    cpy tmp1
    bne scan
matched:
    lda tmp1
return_index:
    ldx #0                      ; cc65 promotes an unsigned byte return
    rts
backward:
    tya
    beq matched
    dey
    jmp scan
mismatch:
    tya
    bcs return_index

nonword:
    sec
    bcs classified

; Contiguous forward letters can bypass the full classifier. CPY clears
; carry on each continuing iteration, so ADC subtracts $41 modulo 256.
forward_letters:
    clc
next_letter:
    lda _s64_editor_scan,y
    and #$7f
    adc #$bf
    cmp #26
    bcs scan                    ; classify digits, underscore and separators
    iny
    cpy tmp1
    bne next_letter
    beq matched
