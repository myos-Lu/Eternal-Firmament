CC      = gcc
LD      = ld
MINGW   = x86_64-w64-mingw32-gcc

KERNEL_INC    = kernel/include
BOOT_DIR      = boot
KI_DIR        = kernel/ki
TD_DIR        = kernel/td
ARCH_DIR      = kernel/arch/x86_64
MM_PMM_DIR    = kernel/mm/pmm
MM_PAGING_DIR = kernel/mm/paging
USER_PUBLIC   = users/public
KEYBOARD_DIR  = drivers/keyboard
DISK_DIR      = drivers/disk
FS_DIR        = kernel/fs
NET_DIR       = drivers/net
AST_DIR       = kernel/ast
DRIVERS_DIR   = drivers
GFX_DIR       = kernel/gfx
SYS_DIR       = kernel/sys

CFLAGS   = -nostdlib -ffreestanding -mno-red-zone -mno-sse -mno-sse2 -mno-mmx -fno-stack-protector -fno-pic -fno-pie -O0 -g -Wall -I$(KERNEL_INC) -I$(TD_DIR) -I$(MM_PMM_DIR) -I$(MM_PAGING_DIR) -I$(KEYBOARD_DIR) -I$(DISK_DIR) -I$(FS_DIR) -I$(NET_DIR) -I$(AST_DIR) -I$(DRIVERS_DIR)/display -I$(DRIVERS_DIR)/input -I$(GFX_DIR) -I$(SYS_DIR) -I$(DRIVERS_DIR)
CFLAGS_W = $(CFLAGS) -fshort-wchar

BOOTLOADER = bootloader.efi
KERNEL     = kernel.elf
IMAGE      = disk.img

KERNEL_OBJS = entry.o irq.o kernel.o utils.o pmm.o paging.o sched.o idt.o syscall.o irq_handler.o keyboard.o ata.o efs.o vfs.o net.o ast.o ahci.o fb.o mouse.o wm.o rtc.o user_image.o toolbox.o launcher.o pong.o regedit.o registry.o i18n.o power.o user_blob.o

.PHONY: all clean run iso

all: $(IMAGE)

$(BOOTLOADER): $(BOOT_DIR)/bootloader.c
	$(MINGW) -nostdlib -shared -Wl,--subsystem,10 -Wl,-e,efi_main -o $@ $<

entry.o: $(ARCH_DIR)/entry.S
	$(CC) -c -nostdlib -ffreestanding -mno-red-zone -fno-pic -fno-pie -o $@ $<

irq.o: $(ARCH_DIR)/irq.S
	$(CC) -c -nostdlib -ffreestanding -mno-red-zone -fno-pic -fno-pie -o $@ $<

kernel.o: $(KI_DIR)/main.c
	$(CC) $(CFLAGS_W) -c $< -o $@

fb.o: $(DRIVERS_DIR)/display/fb.c $(DRIVERS_DIR)/display/fb.h $(KERNEL_INC)/font_cjk.h
	$(CC) $(CFLAGS) -c $< -o $@

mouse.o: $(DRIVERS_DIR)/input/mouse.c $(DRIVERS_DIR)/input/mouse.h
	$(CC) $(CFLAGS) -c $< -o $@

wm.o: $(GFX_DIR)/wm.c $(GFX_DIR)/wm.h
	$(CC) $(CFLAGS) -c $< -o $@

toolbox.o: $(GFX_DIR)/toolbox.c
	$(CC) $(CFLAGS) -c $< -o $@

launcher.o: $(GFX_DIR)/launcher.c $(GFX_DIR)/launcher.h
	$(CC) $(CFLAGS) -c $< -o $@

pong.o: $(GFX_DIR)/pong.c $(GFX_DIR)/pong.h
	$(CC) $(CFLAGS) -c $< -o $@

regedit.o: $(GFX_DIR)/regedit.c $(GFX_DIR)/regedit.h
	$(CC) $(CFLAGS) -c $< -o $@

i18n.o: $(SYS_DIR)/i18n.c $(SYS_DIR)/i18n.h
	$(CC) $(CFLAGS) -c -o $@ $<

registry.o: $(SYS_DIR)/registry.c $(SYS_DIR)/registry.h
	$(CC) $(CFLAGS) -c $< -o $@

rtc.o: $(DRIVERS_DIR)/rtc.c $(DRIVERS_DIR)/rtc.h
	$(CC) $(CFLAGS) -c $< -o $@

pmm.o: $(MM_PMM_DIR)/pmm.c
	$(CC) $(CFLAGS) -c $< -o $@

paging.o: $(MM_PAGING_DIR)/paging.c
	$(CC) $(CFLAGS) -c $< -o $@

sched.o: $(TD_DIR)/sched.c
	$(CC) $(CFLAGS) -c $< -o $@

idt.o: $(ARCH_DIR)/idt.c
	$(CC) $(CFLAGS) -c $< -o $@

syscall.o: $(TD_DIR)/syscall.c
	$(CC) $(CFLAGS_W) -c $< -o $@

irq_handler.o: $(ARCH_DIR)/irq_handler.c
	$(CC) $(CFLAGS) -c $< -o $@

utils.o: $(KI_DIR)/utils.c
	$(CC) $(CFLAGS) -c $< -o $@

keyboard.o: $(KEYBOARD_DIR)/keyboard.c
	$(CC) $(CFLAGS) -c $< -o $@

ata.o: $(DISK_DIR)/ata.c
	$(CC) $(CFLAGS) -c $< -o $@

efs.o: $(FS_DIR)/efs.c
	$(CC) $(CFLAGS) -c $< -o $@

ahci.o: $(DISK_DIR)/ahci.c $(DISK_DIR)/ahci.h
	$(CC) $(CFLAGS) -c -o ahci.o $(DISK_DIR)/ahci.c

ast.o: $(AST_DIR)/ast.c $(AST_DIR)/ast.h
	$(CC) $(CFLAGS) -c -o ast.o $(AST_DIR)/ast.c

net.o: $(NET_DIR)/net.c $(NET_DIR)/net.h
	$(CC) $(CFLAGS) -c -o net.o $(NET_DIR)/net.c

vfs.o: $(FS_DIR)/vfs.c
	$(CC) $(CFLAGS) -c $< -o $@

shell.o: $(USER_PUBLIC)/shell.c
	$(CC) $(CFLAGS) -c $< -o $@

USER_SRC ?= $(USER_PUBLIC)/shell_user.c

user_code.bin: $(USER_SRC) $(USER_PUBLIC)/user.ld $(KERNEL_INC)/build_info.h
	$(CC) -c -nostdlib -ffreestanding -ffunction-sections -fdata-sections -mno-red-zone -fno-pic -fno-pie -O0 -Wall -I$(KERNEL_INC) -o user_code.o $(USER_SRC)
	$(LD) -nostdlib -T $(USER_PUBLIC)/user.ld -o user_code.elf user_code.o
	objcopy -O binary user_code.elf $@

user_blob.o: $(USER_PUBLIC)/user_blob.S user_code.bin
	$(CC) -c -nostdlib -ffreestanding -mno-red-zone -fno-pic -fno-pie -o $@ $<

user_image.o: $(KI_DIR)/user_image.c
	$(CC) $(CFLAGS) -c $< -o $@

power.o: $(KI_DIR)/power.c
	$(CC) $(CFLAGS) -c $< -o $@

SRC_LIST = $(shell find boot kernel drivers users/public -type f \( -name '*.c' -o -name '*.h' -o -name '*.S' -o -name '*.s' -o -name '*.ld' \))

$(KERNEL_INC)/build_info.h: $(SRC_LIST) tools/count_code.py
	@python3 tools/count_code.py $@

$(KERNEL): $(KERNEL_OBJS) $(KERNEL_INC)/build_info.h
	$(LD) -nostdlib -T $(KI_DIR)/kernel.ld -e _start -o $@ $(KERNEL_OBJS)

$(IMAGE): $(BOOTLOADER) $(KERNEL)
	rm -f $(IMAGE)
	dd if=/dev/zero of=$(IMAGE) bs=1M count=64 status=none
	mkfs.fat -F 32 $(IMAGE) >/dev/null
	mmd -i $(IMAGE) ::EFI
	mmd -i $(IMAGE) ::EFI/BOOT
	mcopy -i $(IMAGE) $(BOOTLOADER) ::EFI/BOOT/BOOTX64.EFI
	mcopy -i $(IMAGE) $(KERNEL) ::kernel.elf

FSIMAGE = fs.img

$(FSIMAGE):
	dd if=/dev/zero of=$(FSIMAGE) bs=1M count=64 status=none

run: $(IMAGE) $(FSIMAGE)
	test -f OVMF_VARS.fd || cp /usr/share/OVMF/OVMF_VARS_4M.fd ./OVMF_VARS.fd
	qemu-system-x86_64 -machine pc -m 256M \
	 -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
	 -drive if=pflash,format=raw,file=./OVMF_VARS.fd \
	 -drive file=$(IMAGE),format=raw,if=ide \
	 -drive file=$(FSIMAGE),format=raw,if=ide \
	 -display none -serial stdio -net none

ESP  = esp.img
ISONAME = EternalFirmament.iso

$(ESP): $(BOOTLOADER) $(KERNEL)
	rm -f $(ESP)
	dd if=/dev/zero of=$(ESP) bs=1M count=16 status=none
	mkfs.fat -F 16 -n EFOS_ESP $(ESP) >/dev/null
	mmd -i $(ESP) ::EFI
	mmd -i $(ESP) ::EFI/BOOT
	mcopy -i $(ESP) $(BOOTLOADER) ::EFI/BOOT/BOOTX64.EFI
	mcopy -i $(ESP) $(KERNEL) ::kernel.elf

iso: $(ESP)
	rm -rf isoroot
	mkdir -p isoroot
	cp $(ESP) isoroot/esp.img
	cp README.md SECURITY.md LICENSE public-key.asc BOOT.txt isoroot/
	xorriso -as mkisofs -R -J -V EFOS \
	 -eltorito-platform efi -eltorito-boot esp.img -no-emul-boot \
	 -append_partition 2 0xef esp.img -appended_part_as_gpt -partition_offset 16 \
	 -o $(ISONAME) isoroot/

clean:
	rm -f *.o user_code.elf user_code.bin $(BOOTLOADER) $(KERNEL) $(IMAGE) $(ESP)
	rm -rf isoroot $(ISONAME)
