## PCI-OPL3
PCI sound card with a real Yamaha OPL3 chip for AdLib and OPL3 music.

[![photo](images/thumb.revA.webp)](images/revA.webp)

### Tech specs

* Yamaha YMF262-M (OPL3) and YAC512 stereo DAC
* CH365P PCI interface (32-bit, 5V)
* Optional ATF16V8B for FM port decoding without driver and for LED control
* Stereo line out via a 4-pin header and a 3.5 mm jack
* 2-layer PCB, 79.4x35.2mm

### Motivation

I have a VIA EPIA motherboard, which is a great basis for a compact retro system. Its south bridge supports Sound Blaster emulation, but has no hardware FM (OPL) synthesizer. Getting FM music required a large driver that used a lot of memory and still did not work perfectly.

I wanted a simple PCI card with a real OPL3 chip that would fit inside a compact, low-profile Mini-ITX case. Its audio output could connect directly to the motherboard's CD-IN header and use the onboard mixer, giving me authentic FM sound in DOS games.

[![photo](images/thumb.IMG_20261118_184555.webp)](images/IMG_20261118_184555.jpg)

### Drivers

The optional ATF16V8B allows the card to respond directly at the legacy AdLib/OPL3 ports (`388h-38Bh`) without a driver, provided the motherboard forwards those I/O cycles to the PCI slot. However, accesses through the CH365 can complete faster than on ISA. Some games use repeated reads of the OPL status port as a delay, so faster reads can shorten the wait for timer overflow and make AdLib detection unreliable.

Using a driver is recommended for better compatibility. It adds configurable delays between FM accesses and redirects legacy port accesses to the card's system-assigned PCI I/O range (BAR0). This also allows operation on motherboards such as the EPoX 8RDA3, where accesses to legacy ports do not reach the PCI slots. The ATF16V8B is optional when using PCI redirection.

* [DOS](driver/dos/README.md) - `PCIOPL3.COM` redirects AdLib ports `388h-38Bh` to the card. Supports EMM386, VIA FM trapping and CPU I/O breakpoints.
* [Windows 95/98/Me](driver/win9x/README.md) - VxD for FM music in DOS sessions.

Select AdLib or OPL3 music in the game. Sound Blaster digital sound effects require a separate sound card.

### Navigation

* [pcb/rev.B](pcb/rev.B) - KiCad project
* [release/pcb.rev.B.pdf](https://uzixls.github.io/pci-opl3/release/pcb.rev.B.pdf) - Rev.B board documentation
* [release/bom_interactive.rev.B.html](https://uzixls.github.io/pci-opl3/release/bom_interactive.rev.B.html) - interactive BOM
* [release/gerber.rev.B.zip](https://uzixls.github.io/pci-opl3/release/gerber.rev.B.zip) - fabrication files
* [atf-firmware](atf-firmware) - ATF16V8B source and JEDEC file

### Changelog & current status

* Rev.A - initial release.
* Rev.B - reworked FM port decoding and added a 3.5mm audio jack.
