// Stub IL2CPP methods at runtime (UA_STUB_METHODS), see methodstub.c
#pragma once
void methodstub_init(void);        // once, before Unity starts: reads UA_STUB_METHODS
void methodstub_frame(void *user);  // UnityMain, after each nativeRender
