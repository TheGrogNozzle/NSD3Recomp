// Android: what a desktop player sets in the environment, before the game starts.
//
// An Android app has no environment or command line of its own. So, first thing in
// SDL_main (src/host/main.cpp):
//   - the app's external files folder, /sdcard/Android/data/<package>/files, which needs no
//     permission and which adb can reach, is the base for everything: the game's files in
//     game/ (romfs/ inside), the save in save/, the translated shaders in shaders/;
//   - d3.cfg there holds KEY=VALUE lines (# starts a comment) for the D3_* settings,
//     D3_GAME_DIR and the others included; each becomes an environment variable;
//   - everything the program prints goes to logcat (tag NSD3Recomp) and to d3.log in the
//     save folder.
// See docs/ANDROID.md.
#ifdef __ANDROID__
#include <SDL.h>
#include <SDL_system.h>
#include <android/log.h>
#include <jni.h>

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

namespace {

FILE * g_log;
int g_pipe[2] = {-1, -1};

// Copies what is written to stdout and stderr to logcat, a line at a time, and to the log file.
void * Forward(void *)
{
    char buffer[4096];
    std::string line;
    for (;;)
    {
        ssize_t n = read(g_pipe[0], buffer, sizeof buffer);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        if (g_log)
        {
            fwrite(buffer, 1, static_cast<size_t>(n), g_log);
            fflush(g_log);
        }
        line.append(buffer, static_cast<size_t>(n));
        size_t start = 0;
        for (size_t end; (end = line.find('\n', start)) != std::string::npos; start = end + 1)
        {
            std::string one = line.substr(start, end - start);
            __android_log_write(ANDROID_LOG_INFO, "NSD3Recomp", one.c_str());
        }
        line.erase(0, start);
        if (line.size() > 2048)
        {
            __android_log_write(ANDROID_LOG_INFO, "NSD3Recomp", line.c_str());
            line.clear();
        }
    }
    return nullptr;
}

std::string Trim(const std::string & s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return std::string();
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

void ReadConfig(const std::string & path)
{
    FILE * f = fopen(path.c_str(), "r");
    if (!f)
    {
        __android_log_print(ANDROID_LOG_INFO, "NSD3Recomp", "no %s; defaults only", path.c_str());
        return;
    }
    char raw[4096];
    while (fgets(raw, sizeof raw, f))
    {
        std::string line = Trim(raw);
        if (line.empty() || line[0] == '#')
            continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
        // Only the program's own settings, nothing that changes how the system's libraries behave;
        // and SDL_GAMECONTROLLERCONFIG, a controller's mapping, for a pad SDL reads wrongly (#41).
        if (key.compare(0, 3, "D3_") != 0 && key != "SDL_GAMECONTROLLERCONFIG")
        {
            __android_log_print(ANDROID_LOG_WARN, "NSD3Recomp", "d3.cfg: %s is not a D3_ setting; ignored", key.c_str());
            continue;
        }
        setenv(key.c_str(), value.c_str(), 1);
        __android_log_print(ANDROID_LOG_INFO, "NSD3Recomp", "d3.cfg: %s=%s", key.c_str(), value.c_str());
    }
    fclose(f);
}

bool IsFolder(const std::string & path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// Whether the folder holds any translated shader (<hash>.spv).
bool HasShaders(const std::string & folder)
{
    DIR * dir = opendir(folder.c_str());
    if (!dir)
        return false;
    bool found = false;
    while (dirent * e = readdir(dir))
    {
        size_t n = strlen(e->d_name);
        if (n > 4 && strcmp(e->d_name + n - 4, ".spv") == 0)
        {
            found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

// What is missing from the device, said on screen: the PC puts it there (docs/ANDROID.md).
bool CheckFiles(const std::string & base)
{
    const std::string game = getenv("D3_GAME_DIR"), shaders = getenv("D3_SHADER_CACHE");
    std::string missing;
    if (!IsFolder(game + "/romfs/CPKs"))
        missing += "- the game's files (" + game + "/romfs)\n";
    if (!HasShaders(shaders))
        missing += "- the translated shaders (" + shaders + ")\n";
    if (missing.empty())
        return true;
    fprintf(stderr, "android: missing:\n%s", missing.c_str());
    const std::string text = "This device does not have:\n\n" + missing +
        "\nConnect it to your PC with USB debugging on and run the PC setup's Android step "
        "(NSD3Recomp.exe --android, see docs/ANDROID.md). It copies them into\n" + base + "\n\n"
        "Nothing of the game is downloaded: it comes from your own copy.";
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Diablo III (NSD3Recomp)", text.c_str(), nullptr);
    return false;
}

// ---- The phone's memory and heat, in the log (#41) ----
//
// A phone that runs short of memory slows the game down long before Android closes it, and one
// that is too hot slows its processors down: both look the same in the frame times. So every
// 30 s, and at once when either changes, the log says how much memory the game uses, how much
// the phone has free, Android's low-memory warnings (onTrimMemory) and its heat status
// (PowerManager.getCurrentThermalStatus, Android 10 and later), from D3Activity.

int ActivityInt(JNIEnv * env, const char * method)
{
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!activity)
    {
        return -1;
    }
    int result = -1;
    jclass cls = env->GetObjectClass(activity);
    jmethodID id = cls ? env->GetMethodID(cls, method, "()I") : nullptr;
    if (id)
    {
        result = env->CallIntMethod(activity, id);
    }
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        result = -1;
    }
    if (cls)
    {
        env->DeleteLocalRef(cls);
    }
    env->DeleteLocalRef(activity);
    return result;
}

long MegabytesIn(const char * path, const char * key)
{
    FILE * f = fopen(path, "r");
    if (!f)
    {
        return -1;
    }
    char line[256];
    long kb = -1;
    const size_t n = strlen(key);
    while (fgets(line, sizeof line, f))
    {
        if (strncmp(line, key, n) == 0)
        {
            kb = atol(line + n);
            break;
        }
    }
    fclose(f);
    return kb < 0 ? -1 : kb / 1024;
}

const char * HeatName(int status)
{
    static const char * const kNames[] = {"normal", "light", "moderate", "severe", "critical", "emergency", "shutdown"};
    return status >= 0 && status <= 6 ? kNames[status] : "unknown";
}

const char * TrimName(int level)
{
    switch (level)
    {
    case 5: return "running moderate";
    case 10: return "running low";
    case 15: return "running critical";
    case 20: return "in the background";
    case 40: return "background";
    case 60: return "moderate";
    case 80: return "complete";
    case 1000: return "low memory";
    default: return "none";
    }
}

void * Watch(void *)
{
    JNIEnv * env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());    // attaches this thread
    int lastHeat = -2;
    int seconds = 0;
    for (;; sleep(2), seconds += 2)
    {
        const int heat = env ? ActivityInt(env, "heatStatus") : -1;
        const int trim = env ? ActivityInt(env, "takeTrimLevel") : -1;
        if (heat == lastHeat && trim <= 0 && seconds % 30 != 0)
        {
            continue;
        }
        lastHeat = heat;
        fprintf(stderr, "android: memory: game %ld MB, phone %ld MB free of %ld MB; heat %s; low-memory warning %s\n",
                MegabytesIn("/proc/self/status", "VmRSS:"), MegabytesIn("/proc/meminfo", "MemAvailable:"),
                MegabytesIn("/proc/meminfo", "MemTotal:"), HeatName(heat), TrimName(trim));
    }
    return nullptr;
}

}  // namespace

// The thread running SDL_main, where the window and input live (src/nn/oe/oe.cpp).
extern "C" long d3_android_main_thread = 0;

extern "C" int d3_android_prepare(void)
{
    d3_android_main_thread = gettid();
    const char * external = SDL_AndroidGetExternalStoragePath();
    if (!external)
    {
        __android_log_print(ANDROID_LOG_ERROR, "NSD3Recomp", "no external files folder: %s", SDL_GetError());
        external = SDL_AndroidGetInternalStoragePath();
    }
    const std::string base = external ? external : ".";
    ReadConfig(base + "/d3.cfg");
    setenv("D3_GAME_DIR", (base + "/game").c_str(), 0);
    setenv("D3_SAVE_DIR", (base + "/save").c_str(), 0);
    setenv("D3_SHADER_CACHE", (base + "/shaders").c_str(), 0);
    chdir(base.c_str());

    const std::string save = getenv("D3_SAVE_DIR");
    mkdir(save.c_str(), 0700);
    g_log = fopen((save + "/d3.log").c_str(), "w");
    if (pipe(g_pipe) == 0)
    {
        setvbuf(stdout, nullptr, _IOLBF, 0);
        setvbuf(stderr, nullptr, _IONBF, 0);
        dup2(g_pipe[1], STDOUT_FILENO);
        dup2(g_pipe[1], STDERR_FILENO);
        pthread_t thread;
        pthread_create(&thread, nullptr, Forward, nullptr);
        pthread_detach(thread);
    }
    {
        pthread_t watch;
        if (pthread_create(&watch, nullptr, Watch, nullptr) == 0)
        {
            pthread_detach(watch);
        }
    }
    fprintf(stderr, "android: files in %s; game %s, save %s, shaders %s\n", base.c_str(), getenv("D3_GAME_DIR"),
            save.c_str(), getenv("D3_SHADER_CACHE"));
    return CheckFiles(base) ? 1 : 0;
}
#endif
