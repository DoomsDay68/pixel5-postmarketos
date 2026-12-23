// reboot(LINUX_REBOOT_CMD_RESTART2, "bootloader")
.global _start
_start:
	mov x8, #81		// sync
	svc #0
	ldr x0, =0xfee1dead
	ldr x1, =672274793
	ldr x2, =0xa1b2c3d4
	adr x3, cmd
	mov x8, #142
	svc #0
	mov x0, #1
	mov x8, #93
	svc #0
cmd:	.asciz "bootloader"
