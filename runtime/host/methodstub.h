// Stub IL2CPP methods at runtime (UA_STUB_METHODS) and dump classes' method pointers (UA_METHOD_MAP),
// see methodstub.c
#pragma once
void methodstub_init(void);        // once, before Unity starts: reads UA_STUB_METHODS
void methodmap_init(void);         // once, before Unity starts: reads UA_METHOD_MAP
void methodstub_frame(void *user);  // UnityMain, after each nativeRender
