// Languages that come as Switch language packs (issue 122).
//
// On the Switch, Japanese, Chinese, Korean and the other languages beyond the copy's own come as
// free add-on content, a language pack each, whose archives (jaJP_Common.cpk and the rest) the
// console mounts beside the game's. The port has no add-on content: the setup links a pack's
// archives in with the game's instead (tools/ps4/ps4game.py, language_pack_folders), from a
// language-packs folder in the Switch copy or from the .nup (docs/INSTALL.md). The game then
// finds them where it looks for its own languages (Game.cpp LocaleIsInstalled).
//
// A language the copy has no archives for can still be picked in Options (the game lists every
// Switch language). It used to fall back to the copy's language without a word (the checks
// added for issue 18, cmake/DecompSources.cmake); the patched UIConsoleOptionsDataSource.cpp now
// asks D3LanguageMissing first, which says what is missing and keeps the language in use.
#include "X/Client/Battlenet/Subsystems/ModalNotificationManager.h"
#include "X/Client/UserInterface/Console/ConsoleModalNotificationManager.h"
#include "X/Client/UserInterface/Console/ConsoleScreenManager.h"
#include "X/Client/UserInterface/UIID.h"
#include "X/Common/OnlineService/Callback/Callback.h"
#include "X/Sigma/RefString.h"
#include "X/Sigma/UnicodeText.h"

#include <stdio.h>
#include <string.h>

#include <string>

bool D3LocaleInstalled(const char * code);  // src/nn/fs/fs.cpp

namespace {

void Nothing(const UIID &) {}

const char * LanguageName(const char * code)
{
    static const struct { const char * code; const char * name; } kNames[] = {
        {"enUS", "English (US)"}, {"enGB", "English (UK)"}, {"deDE", "German"}, {"frFR", "French"},
        {"esES", "Spanish (Spain)"}, {"esMX", "Spanish (Latin America)"}, {"itIT", "Italian"},
        {"ptBR", "Portuguese (Brazil)"}, {"ruRU", "Russian"}, {"plPL", "Polish"}, {"jaJP", "Japanese"},
        {"koKR", "Korean"}, {"zhTW", "Traditional Chinese"}, {"zhCN", "Simplified Chinese"},
    };
    for (const auto & entry : kNames)
    {
        if (code && strcmp(code, entry.code) == 0)
        {
            return entry.name;
        }
    }
    return code ? code : "That language";
}

}  // namespace

// True (after saying so) when `eLocale`, picked in Options as the text or spoken language, has no
// archives in this copy; the caller then keeps the language it had.
bool D3LanguageMissing(int32 eLocale, int32 nController)
{
    const char * code = XLocaleToString(eLocale);
    if (eLocale == UnicodeText::GetCurrentLocale() || !code || D3LocaleInstalled(code))
    {
        return false;
    }
    fprintf(stderr, "language: %s is not installed (no %s_Common.cpk in the game's CPKs); add its Switch "
                    "language pack and run the setup again (docs/INSTALL.md)\n", code, code);
    std::string message = std::string(LanguageName(code)) +
        " isn't installed in this copy, so the language stays as it is.\n\n"
        "On the Switch it comes as a free language pack. Put your dump of the pack (its RomFS, holding " +
        code + "_Common.cpk) in a folder named language-packs inside your Switch game folder, or keep the "
        "pack in your .nup, then run the setup again.";
    NotificationCreationParams tParams;
    tParams.nControllerIndex = nController;
    tParams.uszTitle = "Language pack needed";
    tParams.uszMessage = message.c_str();
    tParams.tCallbacks.pfnOnClickOkButton = OnlineService::internal::function_bind_0_1<void, const UIID &, Nothing>();
    ::Console::Screens::GetModalNotificationManager().SetOkNotification(tParams);
    return true;
}
