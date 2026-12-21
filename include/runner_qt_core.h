#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

uint32_t rq_abi_version(void);
const char *rq_core_version(void);

/* Register the JSON event callback (called from core threads;
 * marshal to the UI thread yourself) and start presence/node
 * refresh if already enrolled. Events are single JSON objects:
 * enrollment, nodes, hostState (route/endpoint fields), welcome
 * (route/endpoint fields), endpoints, overview, status, snapshot,
 * output, resized, closed, closing, result, error, presence. */
typedef void (*rq_event_callback)(const char *json, void *ctx);
void rq_init(rq_event_callback callback, void *ctx);

/* One JSON command object: {"cmd": "...", ...}. Commands:
 * enroll, refreshNodes, connect{host,name}, pair{host,name,pin},
 * openSession{host,session,cols,rows}, input{host,session,data},
 * resize/takeControl{host,session,cols,rows},
 * closeSession{host,session}, createChat{host,project?,cols,rows},
 * createShell{host,project?,cwd?,cols,rows}, folders{host,path?},
 * deleteChat{host,tab}, renameChat{host,tab,name},
 * resumeSession{host,session,cols,rows}, markViewed{host,session},
 * setDirectEnabled{enabled}, setManualEndpoint{host,route,address},
 * setLocalEnabled{enabled}. Host "local" is the local runnerd
 * node (connect-only named pipe, same command/event shapes).
 * input data is base64. */
void rq_command(const char *json);

#ifdef __cplusplus
}
#endif
