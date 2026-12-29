/* Roboto Mono (RobotoMono-OFL.txt), for a system that has no fonts at all. It is part of the library's file and is
   read from there only when it is used. LWE_BUILT_IN_FONT is its path. */
__asm__ (".section .rodata\n"
	 ".balign 16\n"
	 ".global lweBuiltInFont\n.hidden lweBuiltInFont\n"
	 "lweBuiltInFont:\n.incbin \"" LWE_BUILT_IN_FONT "\"\n"
	 ".global lweBuiltInFontEnd\n.hidden lweBuiltInFontEnd\n"
	 "lweBuiltInFontEnd:\n.byte 0\n"
	 ".previous\n");
