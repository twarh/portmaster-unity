// Ask the running IL2CPP game about its own job queue state (UA_PROBE_JOB), see probe.c
#pragma once
void probe_init(void);        // once, before Unity starts: reads UA_PROBE_JOB / UA_PROBE_CLASS
void probe_frame(void *user);  // UnityMain, after each nativeRender
