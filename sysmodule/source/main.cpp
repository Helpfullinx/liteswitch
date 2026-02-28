#include <switch.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>

#define INNER_HEAP_SIZE 0x40000

#define LOG_FILE "./config/led-control/log.txt"

void WriteLog(char *buffer)
{
    FILE *log = fopen(LOG_FILE, "a");
    if(log != NULL)
    {
        fprintf(log, "%s\n", buffer);  
    }
    fclose(log);
}


extern "C" {
    u32 __nx_applet_type = AppletType_None;
    u32 __nx_fs_num_sessions = 1;
    
    void __libnx_initheap(void) {
        static u8 inner_heap[INNER_HEAP_SIZE];
        extern void* fake_heap_start;
        extern void* fake_heap_end;
        
        fake_heap_start = inner_heap;
        fake_heap_end = inner_heap + sizeof(inner_heap);
    }
    
    void __appInit(void) {
        Result rc;
        
        rc = setsysInitialize();
        if (R_SUCCEEDED(rc)) {
            SetSysFirmwareVersion fw;
            rc = setsysGetFirmwareVersion(&fw);
            if (R_SUCCEEDED(rc))
                hosversionSet(MAKEHOSVERSION(fw.major, fw.minor, fw.micro));
            setsysExit();
        }

        rc = smInitialize();
        if (R_FAILED(rc))
            diagAbortWithResult(rc);
        
        rc = fsInitialize();
        if (R_FAILED(rc))
            diagAbortWithResult(rc);
        
        rc = fsdevMountSdmc();
        if (R_FAILED(rc))
            diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));

    }
    
    void __appExit(void) {
        fsdevUnmountAll();
        fsExit();
        smExit();
    }
}

// LED service handles
static Service g_ledSrv        = {};
static Service g_ledController = {};
static bool    g_ledInit       = false;

// Debug logging
void debugLog(const char* msg) {
    FILE* f = fopen("sdmc:/config/led-control/debug.log", "a");
    if (f) {
        fprintf(f, "%s\n", msg);
        fclose(f);
    }
}

void debugLogHex(const char* msg, u64 value) {
    FILE* f = fopen("sdmc:/config/led-control/debug.log", "a");
    if (f) {
        fprintf(f, "%s: 0x%lX\n", msg, value);
        fclose(f);
    }
}

// Settings
enum LEDMode { LED_OFF, LED_SOLID, LED_PULSE };

struct LEDSettings {
    LEDMode mode;
    double  brightness;     // 0.0 to 1.0
    u64     pulseInterval;  // milliseconds
    u32     pulseCount;     // 0 = infinite
};

static LEDSettings g_settings = {
    .mode          = LED_OFF,
    .brightness    = 1.0f,
    .pulseInterval = 1000,
    .pulseCount    = 0,
};

// ─── LED Service ─────────────────────────────────────────────────────────────

Result ledInitialize() {
    if (g_ledInit) return 0;
    
    debugLog("LED: Opening led service");
    Result rc = smGetService(&g_ledSrv, "led");
    if (R_FAILED(rc)) {
        debugLogHex("LED: smGetService failed", rc);
        return rc;
    }
    debugLog("LED: Got led service");

    // OpenController (cmd 0) with DeviceCode 0x35000065
    const struct { u32 device_code; } in = { 0x35000065 };
    rc = serviceDispatchIn(&g_ledSrv, 0, in,
        .out_num_objects = 1,
        .out_objects     = &g_ledController
    );

    if (R_SUCCEEDED(rc)) {
        g_ledInit = true;
        debugLog("LED: OpenController SUCCESS");
    } else {
        debugLogHex("LED: OpenController failed", rc);
        serviceClose(&g_ledSrv);
    }
    return rc;
}

void ledExit() {
    if (g_ledInit) {
        serviceClose(&g_ledController);
        serviceClose(&g_ledSrv);
        g_ledInit = false;
    }
}

// IController commands from switchbrew

// StartLighting (cmd 0)
Result ledStartLighting() {
    if (!g_ledInit) {
        debugLog("StartLighting: Not initialized");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    
    debugLog("StartLighting: Calling cmd 0");
    Result rc = serviceDispatch(&g_ledController, 0);
    
    if (R_SUCCEEDED(rc)) {
        debugLog("StartLighting: SUCCESS");
    } else {
        debugLogHex("StartLighting: FAILED", rc);
    }
    return rc;
}

// StopLighting (cmd 1)
Result ledStopLighting() {
    if (!g_ledInit) {
        debugLog("StopLighting: Not initialized");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    
    debugLog("StopLighting: Calling cmd 1");
    Result rc = serviceDispatch(&g_ledController, 1);
    
    if (R_SUCCEEDED(rc)) {
        debugLog("StopLighting: SUCCESS");
    } else {
        debugLogHex("StopLighting: FAILED", rc);
    }
    return rc;
}

// SetConstantBrightness (cmd 18) - takes float
Result ledSetConstantBrightness(double brightness) {
    if (!g_ledInit) {
        debugLog("SetConstantBrightness: Not initialized");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    
    char buf[64];
    snprintf(buf, sizeof(buf), "SetConstantBrightness: %.2f", brightness);
    debugLog(buf);

    const struct { double brightness; } in { 0x0000000000000000 };
    Result rc = serviceDispatchIn(&g_ledController, 18, in);

    if (R_SUCCEEDED(rc)) {
        debugLog("SetConstantBrightness: SUCCESS");
    } else {
        debugLogHex("SetConstantBrightness: FAILED", rc);
    }
    return rc;
}

Result ledGetConstantBrightness() {
    if (!g_ledInit) {
        debugLog("GetConstantBrightness: Not initialized");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }

    double out = -1.0f;

    Result rc = serviceDispatchIn(&g_ledController, 19, out);

    if (R_SUCCEEDED(rc)) {
        debugLog("GetConstantBrightness: SUCCESS");
        debugLogHex("Brightness Value", out);
    } else {
        debugLogHex("GetConstantBrightness: FAILED", rc);
    }
    return rc;
}

// SetPulseInterval (cmd 11) - takes u64 milliseconds
Result ledSetPulseInterval(u64 intervalMs) {
    if (!g_ledInit) {
        debugLog("SetPulseInterval: Not initialized");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    
    char buf[64];
    snprintf(buf, sizeof(buf), "SetPulseInterval: %lu ms", intervalMs);
    debugLog(buf);
    
    const struct { u64 interval; } in = { intervalMs };
    Result rc = serviceDispatchIn(&g_ledController, 11, in);
    
    if (R_SUCCEEDED(rc)) {
        debugLog("SetPulseInterval: SUCCESS");
    } else {
        debugLogHex("SetPulseInterval: FAILED", rc);
    }
    return rc;
}

// SetPulseCount (cmd 13) - takes u32
Result ledSetPulseCount(u32 count) {
    if (!g_ledInit) {
        debugLog("SetPulseCount: Not initialized");
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    }
    
    char buf[64];
    snprintf(buf, sizeof(buf), "SetPulseCount: %u", count);
    debugLog(buf);
    
    const struct { u32 count; } in = { count };
    Result rc = serviceDispatchIn(&g_ledController, 13, in);
    
    if (R_SUCCEEDED(rc)) {
        debugLog("SetPulseCount: SUCCESS");
    } else {
        debugLogHex("SetPulseCount: FAILED", rc);
    }
    return rc;
}

// ─── LED Control ─────────────────────────────────────────────────────────────

void ledOff() {
    debugLog("=== LED OFF ===");
    ledStopLighting();
}

void ledSolid(double brightness) {
    debugLog("=== LED SOLID ===");
    ledStartLighting();
    ledGetConstantBrightness();
    ledSetConstantBrightness(brightness);
}

void ledPulse(u64 intervalMs, u32 count) {
    debugLog("=== LED PULSE ===");
    ledSetPulseInterval(intervalMs);
    ledSetPulseCount(count);
    ledStartLighting();
}

bool checkReload() {
    FILE* f = fopen("sdmc:/config/led-control/reload", "r");
    if (!f) return false;
    fclose(f);
    remove("sdmc:/config/led-control/reload");
    debugLog("=== RELOAD TRIGGERED ===");
    return true;
}

// ─── Config ──────────────────────────────────────────────────────────────────

void writeDefaultConfig() {
    mkdir("sdmc:/config", 0777);
    mkdir("sdmc:/config/led-control", 0777);
    FILE* f = fopen("sdmc:/config/led-control/config.txt", "w");
    if (!f) return;
    fprintf(f,
        "# LED Control\n"
        "# mode: off | solid | pulse\n"
        "# brightness: 0.0 to 1.0\n"
        "# pulse_interval: milliseconds\n"
        "# pulse_count: 0 = infinite\n\n"
        "mode=solid\n"
        "brightness=1.0\n"
        "pulse_interval=1000\n"
        "pulse_count=0\n"
    );
    fclose(f);
}

void loadConfig() {
    debugLog("=== LOAD CONFIG ===");
    FILE* f = fopen("sdmc:/config/led-control/config.txt", "r");
    if (!f) { writeDefaultConfig(); return; }

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = line;
        char* val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        char* nl = strchr(val, '\n');
        if (nl) *nl = '\0';
        char* end = val + strlen(val) - 1;
        while (end > val && (*end == ' ' || *end == '\t' || *end == '\r')) *end-- = '\0';

        if (strcmp(key, "mode") == 0) {
            char buf[128];
            snprintf(buf, sizeof(buf), "Config: mode='%s'", val);
            debugLog(buf);
            
            if      (strcmp(val, "solid") == 0) g_settings.mode = LED_SOLID;
            else if (strcmp(val, "pulse") == 0) g_settings.mode = LED_PULSE;
            else                                g_settings.mode = LED_OFF;
        }
        else if (strcmp(key, "brightness") == 0) {
            g_settings.brightness = atof(val);
            char buf[64];
            snprintf(buf, sizeof(buf), "Config: brightness=%.2f", g_settings.brightness);
            debugLog(buf);
        }
        else if (strcmp(key, "pulse_interval") == 0) {
            g_settings.pulseInterval = (u64)atoi(val);
        }
        else if (strcmp(key, "pulse_count") == 0) {
            g_settings.pulseCount = (u32)atoi(val);
        }
    }
    fclose(f);

    if (g_settings.brightness < 0.0f) g_settings.brightness = 0.0f;
    if (g_settings.brightness > 1.0f) g_settings.brightness = 1.0f;
    if (g_settings.pulseInterval < 50) g_settings.pulseInterval = 50;
}

void applyConfig() {
    debugLog("=== APPLY CONFIG ===");
    
    char buf[64];
    snprintf(buf, sizeof(buf), "Mode: %d (OFF=0, SOLID=1, PULSE=2)", (int)g_settings.mode);
    debugLog(buf);
    
    switch (g_settings.mode) {
        case LED_OFF:
            ledOff();
            break;
            
        case LED_SOLID:
            ledSolid(g_settings.brightness);
            break;
            
        case LED_PULSE:
            ledPulse(g_settings.pulseInterval, g_settings.pulseCount);
            break;
    }
}

// ─── Main ────────────────────────────────────────────────────────────────────

int main(int argc, char* argv[]) {
    remove("sdmc:/config/led-control/debug.log");
    debugLog("=== SYSMODULE START ===");
    
    Result rc = ledInitialize();
    if (R_FAILED(rc)) {
        debugLog("=== LED INIT FAILED ===");
        return 0;
    }

    loadConfig();
    applyConfig();

    while (true) {
        if (checkReload()) {
            loadConfig();
            applyConfig();
        }
        svcSleepThread(500000000ULL);
    }

    ledExit();
    return 0;
}
