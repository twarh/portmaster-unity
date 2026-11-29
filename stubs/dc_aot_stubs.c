/* Link-time stubs for Windows-only natives referenced by the Dead Cells
 * Windows GL bytecode (hlboot.dat carved from deadcells_gl.exe).
 *
 * hl2llvm AOT links native calls as direct C symbols; .hdll plugins are NOT
 * link inputs, so these definitions must be present in libaot_runtime.a
 * (the only archive hl2llvm pulls from -L). All return 0/false so the Haxe
 * side sees the integration as unavailable.
 */
#define STUB(name) __attribute__((used, noinline, visibility("default"))) \
    long name(void) { return 0; }

STUB(chroma_init)
STUB(chroma_release)
STUB(chroma_setKeyboardKeysEffect)
STUB(chroma_setMouseEffect)
STUB(chroma_setMousepadEffect)
STUB(chroma_setKeypadEffect)
STUB(chroma_setHeadsetEffect)
STUB(chroma_setLinkedEffect)
STUB(discord_init)
STUB(discord_update_state)
STUB(discord_update_largeImageKey)
STUB(discord_update_largeImageText)
STUB(discord_update_smallImageKey)
STUB(discord_update_smallImageText)
