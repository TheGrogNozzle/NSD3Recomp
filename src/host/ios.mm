// iOS and iPadOS: what a desktop player sets in the environment, before the game starts.
//
// An iOS app has no environment or command line of its own, as on Android
// (src/host/android.cpp). So, first thing in SDL_main (src/host/main.cpp):
//   - the app's Documents folder is the base for everything: the game's files in game/
//     (romfs/ inside), the save in save/, the translated shaders in shaders/. The Files app
//     and Finder (with the device connected) can reach it (UIFileSharingEnabled in
//     cmake/ios/Info.plist.in), and so can `xcrun simctl get_app_container` in the Simulator;
//   - d3.cfg there holds KEY=VALUE lines (# starts a comment) for the D3_* settings,
//     D3_GAME_DIR and the others included; each becomes an environment variable;
//   - everything the program prints goes to save/d3.log as well as to the process's own
//     standard error (which `xcrun simctl launch --console-pty` and Xcode's console show).
// See docs/IOS.md.
#ifdef D3_IOS
#include <SDL.h>
#include <SDL_syswm.h>
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <mutex>
#include <string>

// The UIScene life cycle (cmake/ios/Info.plist.in). Apps built with the iOS 27 SDK must use it
// or UIKit stops them at launch; SDL2's UIKit code only knows the older, scene-less one, and
// makes its window with no scene, which is then never shown. So the app has one scene, taken
// here, and d3_ios_attach_window puts SDL's window into it.
static UIWindowScene * g_scene;

@interface D3SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(strong, nonatomic) UIWindow * window;
@end

@implementation D3SceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options
{
    if ([scene isKindOfClass:[UIWindowScene class]])
        g_scene = (UIWindowScene *)scene;
}
@end

namespace {

FILE * g_log;
int g_pipe[2] = {-1, -1};
int g_console = -1;    // the process's standard error as it was at start

// Copies what is written to stdout and stderr to the log file and the original stderr.
void * Forward(void *)
{
    char buffer[4096];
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
        if (g_console >= 0 && write(g_console, buffer, static_cast<size_t>(n)) < 0)
        {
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
        fprintf(stderr, "ios: no %s; defaults only\n", path.c_str());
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
        // Only the program's own settings: nothing that changes how the system's libraries behave.
        if (key.compare(0, 3, "D3_") != 0)
        {
            fprintf(stderr, "d3.cfg: %s is not a D3_ setting; ignored\n", key.c_str());
            continue;
        }
        setenv(key.c_str(), value.c_str(), 1);
        fprintf(stderr, "d3.cfg: %s=%s\n", key.c_str(), value.c_str());
    }
    fclose(f);
}

bool IsFolder(const std::string & path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// Whether the folder holds any translated shader (<hash>.metal).
bool HasShaders(const std::string & folder)
{
    DIR * dir = opendir(folder.c_str());
    if (!dir)
        return false;
    bool found = false;
    while (dirent * e = readdir(dir))
    {
        size_t n = strlen(e->d_name);
        if (n > 6 && strcmp(e->d_name + n - 6, ".metal") == 0)
        {
            found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

// What is missing from the device, said on screen: the Mac puts it there (docs/IOS.md).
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
    fprintf(stderr, "ios: missing:\n%s", missing.c_str());
    const std::string text = "This device does not have:\n\n" + missing +
        "\nCopy them from your Mac into the app's Documents folder with tools/ios_setup.py "
        "(see docs/IOS.md):\n" + base + "\n\n"
        "Nothing of the game is downloaded: it comes from your own copy.";
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Diablo III (NSD3Recomp)", text.c_str(), nullptr);
    return false;
}

}  // namespace

// Called by src/host/window.cpp once SDL has made the game's window.
extern "C" void d3_ios_attach_window(SDL_Window * window)
{
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!window || !SDL_GetWindowWMInfo(window, &info) || !info.info.uikit.window)
    {
        fprintf(stderr, "ios: no UIKit window to show: %s\n", SDL_GetError());
        return;
    }
    // The scene connects as the app starts; wait a little for it if it has not yet.
    for (int i = 0; !g_scene && i < 200; i++)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
    if (!g_scene)
    {
        for (UIScene * scene in [UIApplication sharedApplication].connectedScenes)
            if ([scene isKindOfClass:[UIWindowScene class]])
                g_scene = (UIWindowScene *)scene;
    }
    if (!g_scene)
    {
        fprintf(stderr, "ios: no window scene; nothing will be shown\n");
        return;
    }
    UIWindow * uiWindow = info.info.uikit.window;
    uiWindow.windowScene = g_scene;
    uiWindow.frame = g_scene.coordinateSpace.bounds;
    [uiWindow makeKeyAndVisible];
    fprintf(stderr, "ios: window shown in its scene, %.0fx%.0f points\n", uiWindow.bounds.size.width, uiWindow.bounds.size.height);
}

// The folders' settings (D3_SAVE_DIR and the rest) and d3.cfg's, once. Code that runs before
// main asks for the save folder (the mods' settings, src/host/mod_settings.cpp, through
// d3_save_dir in src/nn/fs/fs.cpp, which keeps the first answer), so it calls this too: had it
// read D3_SAVE_DIR first, mods.txt went to the Mac build's folder, which a device does not
// have, and a setting chosen in the Options menu was lost at the next start.
// A function's static, not a global: this can run before the file's globals are constructed.
static std::string & Base()
{
    static std::string s_base;
    return s_base;
}
extern "C" void d3_ios_env(void)
{
    static std::once_flag once;
    std::call_once(once, [] {
        std::string & base = Base();
        base = ".";
        @autoreleasepool
        {
            NSArray<NSString *> * paths = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
            if (paths.count)
                base = paths.firstObject.UTF8String;
        }
        ReadConfig(base + "/d3.cfg");
        setenv("D3_GAME_DIR", (base + "/game").c_str(), 0);
        setenv("D3_SAVE_DIR", (base + "/save").c_str(), 0);
        setenv("D3_SHADER_CACHE", (base + "/shaders").c_str(), 0);
    });
}

extern "C" int d3_ios_prepare(void)
{
    d3_ios_env();
    const std::string base = Base();
    if (chdir(base.c_str()) != 0)
        fprintf(stderr, "ios: cannot enter %s\n", base.c_str());

    const std::string save = getenv("D3_SAVE_DIR");
    mkdir(save.c_str(), 0700);
    g_log = fopen((save + "/d3.log").c_str(), "w");
    g_console = dup(STDERR_FILENO);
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
    fprintf(stderr, "ios: files in %s; game %s, save %s, shaders %s\n", base.c_str(), getenv("D3_GAME_DIR"),
            save.c_str(), getenv("D3_SHADER_CACHE"));
    return CheckFiles(base) ? 1 : 0;
}
#endif
