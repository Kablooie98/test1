; Fast 6502 assembly renderer for 80-column 4x8 Hi-Res Bitmap mode
; void __fastcall__ bmp80_render_cells(uint8_t *bmp, const uint8_t *src, uint8_t full_cells);

        .include "zeropage.inc"

        .import popax
        .import _font4x8_r0, _font4x8_r1, _font4x8_r2, _font4x8_r3
        .import _font4x8_r4, _font4x8_r5, _font4x8_r6, _font4x8_r7

        .export _bmp80_render_cells

cells_left = regsave
cL_tmp     = regsave + 1
cR_tmp     = regsave + 2

        .segment "CODE"

_bmp80_render_cells:
        sta cells_left          ; full_cells (uint8_t) in A
        jsr popax
        sta ptr2                ; src lo
        stx ptr2+1              ; src hi
        jsr popax
        sta ptr1                ; bmp lo
        stx ptr1+1              ; bmp hi

        lda cells_left
        bne b80_loop
        rts

b80_loop:
        ldy #0
        lda (ptr2),y
        and #$7F
        sta cL_tmp
        iny
        lda (ptr2),y
        and #$7F
        sta cR_tmp

        clc
        lda ptr2
        adc #2
        sta ptr2
        bcc :+
        inc ptr2+1
:

        .macro RENDER_80_ROW row_idx, tbl
        ldx cL_tmp
        lda tbl,x
        and #$F0
        sta tmp1
        ldx cR_tmp
        lda tbl,x
        and #$0F
        ora tmp1
        ldy #row_idx
        sta (ptr1),y
        .endmacro

        RENDER_80_ROW 0, _font4x8_r0
        RENDER_80_ROW 1, _font4x8_r1
        RENDER_80_ROW 2, _font4x8_r2
        RENDER_80_ROW 3, _font4x8_r3
        RENDER_80_ROW 4, _font4x8_r4
        RENDER_80_ROW 5, _font4x8_r5
        RENDER_80_ROW 6, _font4x8_r6
        RENDER_80_ROW 7, _font4x8_r7

        clc
        lda ptr1
        adc #8
        sta ptr1
        bcc :+
        inc ptr1+1
:
        dec cells_left
        beq b80_done
        jmp b80_loop

b80_done:
        rts
