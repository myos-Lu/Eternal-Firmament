.section .rodata
.global user_blob_start
.global user_blob_end
user_blob_start:
.incbin "user_init.bin"
user_blob_end:
