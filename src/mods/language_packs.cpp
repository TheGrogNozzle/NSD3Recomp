// Languages that come as Switch language packs (issue 122).
//
// On the Switch, the spoken Japanese, Chinese, Korean and other languages beyond the copy's own
// come as free add-on content, a language pack each, whose archives (jpJP_Common.cpk and the
// rest: the game's code for Japanese is jpJP) the console mounts beside the game's. Their text is
// in the game's own archives already: with an empty jpJP_Common.cpk and no pack, Japanese text
// shows in full. The port has no add-on content: the setup links a pack's
// archives in with the game's instead (tools/ps4/ps4game.py, language_pack_folders), from a
// language-packs folder in the Switch copy or from the .nup (docs/INSTALL.md). The game then
// finds them where it looks for its own languages (Game.cpp LocaleIsInstalled).
//
// A spoken language the copy has no archives for can still be picked in Options (the game lists
// every Switch language). It used to fall back to the copy's language without a word (the checks
// added for issue 18, cmake/DecompSources.cmake), and so did every text language but the copy's,
// although a Switch copy has their text. The patched UIConsoleOptionsDataSource.cpp now asks
// D3LanguageMissing first, which says what is missing and keeps the language in use, and the
// text checks ask D3TextLocaleInstalled, which only a PS4 copy can fail.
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
        {"ptBR", "Portuguese (Brazil)"}, {"ruRU", "Russian"}, {"plPL", "Polish"},
        {"jpJP", "Japanese"}, {"koKR", "Korean"}, {"zhTW", "Chinese (Traditional)"},
        {"ztCN", "Chinese (Simplified)"}, {"zhCN", "Chinese (Simplified)"},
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

// Whether the copy has the text of a language (its code, as jpJP). A PS4 copy has only its own
// languages' (issue 18: a European copy has no enUS, a Brazilian one no English at all); a Switch
// copy has the text of every language the game lists, language packs or not (issue 122).
bool D3TextLocaleInstalled(const char * code)
{
#ifdef D3_NO_SWITCH
    return D3LocaleInstalled(code);
#else
    return code != NULL;
#endif
}

// True (after saying so) when `eLocale`, picked in Options as the text (`text`) or spoken
// language, has no archives in this copy; the caller then keeps the language it had.
bool D3LanguageMissing(int32 eLocale, int32 nController, bool text)
{
    const char * code = XLocaleToString(eLocale);
    if (eLocale == UnicodeText::GetCurrentLocale() || !code ||
        (text ? D3TextLocaleInstalled(code) : D3LocaleInstalled(code)))
    {
        return false;
    }
    const char * title;
    std::string message;
#ifdef D3_NO_SWITCH
    // A PS4 copy has only its own languages, and the PS4 has no language packs.
    fprintf(stderr, "language: %s is not in this copy (no %s_Common.cpk in its CPKs)\n", code, code);
    title = "Language not in this copy";
    message = std::string(LanguageName(code)) + " isn't in your PS4 copy, so the language stays as it is.";
#else
    fprintf(stderr, "language: spoken %s is not installed (no %s_Common.cpk in the game's CPKs); add its Switch "
                    "language pack and run the setup again (docs/INSTALL.md)\n", code, code);
    title = "Language pack needed";
    message = "Spoken " + std::string(LanguageName(code)) +
        " isn't installed in this copy, so the spoken language stays as it is.\n\n"
        "On the Switch it comes as a free language pack. Put your dump of the pack (its RomFS, holding " +
        code + "_Common.cpk) in a folder named language-packs inside your Switch game folder, or keep the "
        "pack in your .nup, then run the setup again.";
#endif
    NotificationCreationParams tParams;
    tParams.nControllerIndex = nController;
    tParams.uszTitle = title;
    tParams.uszMessage = message.c_str();
    tParams.tCallbacks.pfnOnClickOkButton = OnlineService::internal::function_bind_0_1<void, const UIID &, Nothing>();
    ::Console::Screens::GetModalNotificationManager().SetOkNotification(tParams);
    return true;
}
