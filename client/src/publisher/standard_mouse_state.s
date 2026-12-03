.setcpu "6502"
.include "c64.inc"

.import mcb_spritememory, mcb_spritepointer
.constructor capture_mouse_state, 8
.destructor restore_mouse_state

; cc65's default pointer constructor (priority 7) replaces this sprite
; before main runs. Startup clears BSS after constructors on the C64.
.data
sprite_data:    .res 64
sprite_pointer: .res 1
sprite_x:       .res 1
sprite_y:       .res 1
sprite_high_x:  .res 1
sprite_enable:  .res 1
sprite_color:   .res 1
cia_port_b:     .res 1
cia_ddra:       .res 1
cia_ddrb:       .res 1

.segment "ONCE"
capture_mouse_state:
    php
    sei
    ldx #63
@copy:
    lda mcb_spritememory,x
    sta sprite_data,x
    dex
    bpl @copy
    lda mcb_spritepointer
    sta sprite_pointer
    lda VIC_SPR0_X
    sta sprite_x
    lda VIC_SPR0_Y
    sta sprite_y
    lda VIC_SPR_HI_X
    and #1
    sta sprite_high_x
    lda VIC_SPR_ENA
    and #1
    sta sprite_enable
    lda VIC_SPR0_COLOR
    sta sprite_color
    lda CIA1_PRB
    sta cia_port_b
    lda CIA1_DDRA
    sta cia_ddra
    lda CIA1_DDRB
    sta cia_ddrb
    plp
    rts

.code
restore_mouse_state:
    php
    sei
    ldx #63
@copy:
    lda sprite_data,x
    sta mcb_spritememory,x
    dex
    bpl @copy
    lda sprite_pointer
    sta mcb_spritepointer
    lda sprite_x
    sta VIC_SPR0_X
    lda sprite_y
    sta VIC_SPR0_Y
    lda VIC_SPR_HI_X
    and #$fe
    ora sprite_high_x
    sta VIC_SPR_HI_X
    lda sprite_color
    sta VIC_SPR0_COLOR
    lda VIC_SPR_ENA
    and #$fe
    ora sprite_enable
    sta VIC_SPR_ENA
    ; Exiting on a click can leave the 1351 driver's keyboard masking active.
    lda cia_port_b
    sta CIA1_PRB
    lda cia_ddra
    sta CIA1_DDRA
    lda cia_ddrb
    sta CIA1_DDRB
    plp
    rts
