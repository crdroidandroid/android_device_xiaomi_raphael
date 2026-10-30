.section .data.rel.ro,"aw",%progbits
.balign 16
.global proxy_slim
.type proxy_slim,%object
proxy_slim:
    .quad 8
    .quad proxy_method_table
    .quad 0, 0
    .quad hvx_meta_1e10
    .quad hvx_meta_1e20
    .quad hvx_meta_1e50
.size proxy_slim,56

.org proxy_slim + 0x40
proxy_method_table:
    .quad proxy_method_0, proxy_method_1, proxy_method_2, proxy_method_3
    .quad proxy_method_4, proxy_method_5, proxy_method_2, proxy_method_5

.org proxy_slim + 0x80
proxy_method_0:
    .long 0x00020001, 4, 0, 2, 2, 0
    .quad proxy_slim + 0x198, 0x104

.org proxy_slim + 0xa8
proxy_method_1:
    .quad 0x10, 0x0000000100000000, 1
    .quad proxy_slim + 0x1a8, 1

.org proxy_slim + 0xd0
proxy_method_2:
    .zero 40

.org proxy_slim + 0xf8
proxy_method_3:
    .long 0x00010000, 4
    .quad 0x0000000100000000, 1
    .quad proxy_slim + 0x188, 4

.org proxy_slim + 0x120
proxy_method_4:
    .long 0x00010010, 4, 0, 4
    .quad 2
    .quad proxy_slim + 0x188, 4

.org proxy_slim + 0x148
proxy_method_5:
    .long 0x00010000, 12
    .long 0, 3
    .quad 3
    .quad proxy_slim + 0x170, 4

.org proxy_slim + 0x170
    .quad hvx_meta_1f78, hvx_meta_1f78, hvx_meta_1f78
    .quad hvx_meta_1f38, hvx_meta_1f58, hvx_meta_1ed8
    .quad hvx_meta_1ef8, hvx_meta_1f18

.section .rodata.hvx_metadata,"a",%progbits
.balign 8
hvx_meta_1e10:
    .short 7, 12, 16, 10, 4, 15, 14, 0
hvx_meta_1e20:
    .short 0x13, 0x49, 0x5e, 0x3d, 0x22, 0x55, 0x78, 0x73
    .short 0x7c, 0x80, 0x30, 0x55, 0x6d, 0x80, 0, 0x66
    .short 0x68
    .zero 14
hvx_meta_1e50:
    .asciz "hap_disable_clocks"
    .asciz "hap_set_clocks"
    .asciz "mapunmap_phys"
    .asciz "send_command"
    .asciz "dcvs_enable"
hvx_meta_1ed8:
    .quad 0x10, 0, 0, 0x804
hvx_meta_1ef8:
    .quad 8, 0x00000000deadc0de, 0, 0x30800
hvx_meta_1f18:
    .quad 8, 0x00000000deadc0de, 0, 0x800
hvx_meta_1f38:
    .quad 4, 0, 0, 0x403
hvx_meta_1f58:
    .quad 0xc, 0, 0, 0x820
hvx_meta_1f78:
    .quad 4, 0, 1, 0x402

.section .note.GNU-stack,"",%progbits
.balign 16
