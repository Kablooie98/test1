; Fast 6502 assembly renderer for 64-column 5x8 Hi-Res Bitmap mode
; void __fastcall__ bmp64_render_groups(uint8_t *bmp, const uint8_t *src, uint8_t avail);

        .include "zeropage.inc"

        .import popax
        .import _font5x8_r0, _font5x8_r1, _font5x8_r2, _font5x8_r3
        .import _font5x8_r4, _font5x8_r5, _font5x8_r6, _font5x8_r7

        .export _bmp64_render_groups

c0         = ptr3
c1         = ptr3 + 1
c2         = ptr4
c3         = ptr4 + 1
c4         = tmp1
c5         = tmp2
c6         = tmp3
c7         = tmp4
avail_left = regsave
tmpB       = regsave + 1
tmpA       = regsave + 2
row_k      = regsave + 3

        .segment "RODATA"
ft_lo:
        .byte <(_font5x8_r0), <(_font5x8_r1), <(_font5x8_r2), <(_font5x8_r3)
        .byte <(_font5x8_r4), <(_font5x8_r5), <(_font5x8_r6), <(_font5x8_r7)
ft_hi:
        .byte >(_font5x8_r0), >(_font5x8_r1), >(_font5x8_r2), >(_font5x8_r3)
        .byte >(_font5x8_r4), >(_font5x8_r5), >(_font5x8_r6), >(_font5x8_r7)

        .segment "CODE"

_bmp64_render_groups:
        sta avail_left          ; avail (uint8_t) in A
        jsr popax
        sta ptr2                ; src lo
        stx ptr2+1              ; src hi
        jsr popax
        sta ptr1                ; bmp lo
        stx ptr1+1              ; bmp hi

        lda avail_left
        bne :+
        jmp b64_done
:

b64_group_loop:
        lda avail_left
        cmp #8
        bcc b64_partial

        sec
        sbc #8
        sta avail_left

        ldy #0
        lda (ptr2),y
        and #$7F
        sta c0
        iny
        lda (ptr2),y
        and #$7F
        sta c1
        iny
        lda (ptr2),y
        and #$7F
        sta c2
        iny
        lda (ptr2),y
        and #$7F
        sta c3
        iny
        lda (ptr2),y
        and #$7F
        sta c4
        iny
        lda (ptr2),y
        and #$7F
        sta c5
        iny
        lda (ptr2),y
        and #$7F
        sta c6
        iny
        lda (ptr2),y
        and #$7F
        sta c7

        clc
        lda ptr2
        adc #8
        sta ptr2
        bcc b64_scanlines
        inc ptr2+1
        jmp b64_scanlines

b64_partial:
        lda #$20
        sta c0
        sta c1
        sta c2
        sta c3
        sta c4
        sta c5
        sta c6
        sta c7

        ldx avail_left
        lda #0
        sta avail_left

        ldy #0
        lda (ptr2),y
        and #$7F
        sta c0
        dex
        beq b64_scanlines
        iny
        lda (ptr2),y
        and #$7F
        sta c1
        dex
        beq b64_scanlines
        iny
        lda (ptr2),y
        and #$7F
        sta c2
        dex
        beq b64_scanlines
        iny
        lda (ptr2),y
        and #$7F
        sta c3
        dex
        beq b64_scanlines
        iny
        lda (ptr2),y
        and #$7F
        sta c4
        dex
        beq b64_scanlines
        iny
        lda (ptr2),y
        and #$7F
        sta c5
        dex
        beq b64_scanlines
        iny
        lda (ptr2),y
        and #$7F
        sta c6

b64_scanlines:
        lda #0
        sta row_k

b64_scan_loop:
        ldx row_k
        lda ft_lo,x
        sta p0_ld+1
        sta p1_ld+1
        sta p2_ld+1
        sta p3_ld+1
        sta p4_ld+1
        sta p5_ld+1
        sta p6_ld+1
        sta p7_ld+1
        lda ft_hi,x
        sta p0_ld+2
        sta p1_ld+2
        sta p2_ld+2
        sta p3_ld+2
        sta p4_ld+2
        sta p5_ld+2
        sta p6_ld+2
        sta p7_ld+2

        ; Cell 0: bmp[k] = (p0 << 3) | (p1 >> 2)
        ldx c0
p0_ld:  lda $FFFF,x
        asl a
        asl a
        asl a
        sta tmpA

        ldx c1
p1_ld:  lda $FFFF,x
        sta tmpB
        lsr a
        lsr a
        ora tmpA
        ldy row_k
        sta (ptr1),y

        ; Cell 1: bmp[8+k] = (p1 << 6) | (p2 << 1) | (p3 >> 4)
        lda tmpB
        ror a
        ror a
        ror a
        and #$C0
        sta tmpA

        ldx c2
p2_ld:  lda $FFFF,x
        asl a
        ora tmpA
        sta tmpA

        lda row_k
        ora #$08
        tay
        ldx c3
p3_ld:  lda $FFFF,x
        sta tmpB
        cmp #$10
        lda tmpA
        adc #$00
        sta (ptr1),y

        ; Cell 2: bmp[16+k] = (p3 << 4) | (p4 >> 1)
        lda tmpB
        asl a
        asl a
        asl a
        asl a
        sta tmpA

        lda row_k
        ora #$10
        tay
        ldx c4
p4_ld:  lda $FFFF,x
        sta tmpB
        lsr a
        ora tmpA
        sta (ptr1),y

        ; Cell 3: bmp[24+k] = (p4 << 7) | (p5 << 2) | (p6 >> 3)
        lda tmpB
        lsr a
        lda #$00
        ror a
        sta tmpA

        ldx c5
p5_ld:  lda $FFFF,x
        asl a
        asl a
        ora tmpA
        sta tmpA

        lda row_k
        ora #$18
        tay
        ldx c6
p6_ld:  lda $FFFF,x
        sta tmpB
        lsr a
        lsr a
        lsr a
        ora tmpA
        sta (ptr1),y

        ; Cell 4: bmp[32+k] = (p6 << 5) | p7
        lda row_k
        clc
        adc #$20
        tay

        lda tmpB
        ror a
        ror a
        ror a
        ror a
        and #$E0
        sta tmpA

        ldx c7
p7_ld:  lda $FFFF,x
        ora tmpA
        sta (ptr1),y

        inc row_k
        lda row_k
        cmp #8
        bcs :+
        jmp b64_scan_loop
:

        clc
        lda ptr1
        adc #40
        sta ptr1
        bcc :+
        inc ptr1+1
:
        lda avail_left
        bne :+
        jmp b64_done
:
        jmp b64_group_loop

b64_done:
        rts
