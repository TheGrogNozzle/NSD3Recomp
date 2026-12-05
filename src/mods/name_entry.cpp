// The Name Entry mod (D3_MOD_NAME_ENTRY): hero names typed in the game, as on the PC.
//
// The Switch build asks for a hero's name with the system's on-screen keyboard
// (Console::Utilities::ShowKeyboardForUser), which a computer does not have. With the mod
// the game shows its own dialog instead: the console's OK/Cancel scroll, titled and worded
// as the keyboard would have been, with the PC's text field (UIEdit, still in the Switch
// build with its textures) added under the message and holding the name the game
// suggests. The keyboard types into it (src/host/window.cpp stops it acting as a
// controller meanwhile); Return or A accepts, Escape or B cancels. With only a controller,
// A accepts the suggested name.
//
// The answer goes back to the game the way the keyboard's did, through the same queued
// callback (the patched UtilitiesNX64.cpp's D3ModNameEntryDeliver).
//
// The same dialog asks for other text too (D3TextPromptShow): the online server's address
// and passcode (src/mods/online_menu.cpp). A passcode shows as stars.
//
// D3_HERO_NAME, D3_HEADLESS, D3_INPUT_SCRIPT and D3_MOUSE_SCRIPT keep the old behaviour
// (the name is D3_HERO_NAME or "Hero" at once, src/nn/swkbd/), so timed runs do not stop
// at the dialog.
#include "X/Client/Battlenet/Subsystems/ModalNotificationManager.h"
#include "X/Client/Input/Input.h"
#include "X/Client/UserInterface/Console/ConsoleModalNotificationManager.h"
#include "X/Client/UserInterface/Console/ConsoleScreenManager.h"
#include "X/Client/UserInterface/Controls/UIEditControl.h"
#include "X/Client/UserInterface/Controls/UIStackPanelControl.h"
#include "X/Client/UserInterface/Controls/UITextControl.h"
#include "X/Client/UserInterface/Controls/UIWindowControl.h"
#include "X/Client/UserInterface/UI.h"
#include "X/Client/UserInterface/UIID.h"
#include "X/Client/UserInterface/UIMessage.h"
#include "X/Client/UserInterface/UITypes.h"
#include "X/Common/OnlineService/Callback/Callback.h"
#include "X/Common/SNO/SNOName.h"
#include "X/Sigma/RefString.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

UIEdit & UI_GetEditFromID(const UIID & id);                                    // UI.cpp
UIStackPanel & UI_GetStackPanelFromID(const UIID & id);                        // UI.cpp
void UI_SetKeyboardFocus(const UIID & id);                                     // UI.cpp
const UIID & UI_GetKeyboardFocus();                                            // UI.cpp
BOOL UI_SendMessage(const UIID & idRecipient, const UIMsg & msg, const uintptr dwParam);  // UI.cpp

extern "C" {
// src/host/window.h
enum {
    D3_TEXT_CHARACTERS = 0,
    D3_TEXT_BACKSPACE, D3_TEXT_DELETE, D3_TEXT_LEFT, D3_TEXT_RIGHT, D3_TEXT_HOME, D3_TEXT_END,
    D3_TEXT_RETURN, D3_TEXT_ESCAPE,
};
struct d3_text_event {
    int key;
    char utf8[32];
};
void d3_text_capture(int on);
int d3_text_take(struct d3_text_event * out, int max);
}

namespace Console { namespace Utilities {
typedef OnlineService::Callback<void(int, CRefString)> StringInputCallback;
void D3ModNameEntryDeliver(StringInputCallback cb, BOOL bSuccess, LPCSTR szText);  // UtilitiesNX64.cpp (patched)
}}

namespace {

struct Prompt {
    bool open;                  // asked and not yet answered
    bool asking;                // inside SetOkCancelNotification, which may build the dialog at once
    ModalNotificationId id;
    UIID idEdit;
    bool focused;
    std::string initial;
    std::string text;           // the field's text, kept as it changes
    int maxChars;
    Console::Utilities::StringInputCallback cb;
    void (*done)(bool accepted, const char * text);   // D3TextPromptShow's, instead of cb
    bool secret;                // shown as stars; secretText holds what was typed
    std::string secretText;
};
Prompt g;

// The PC's field, deaf to the controller. Given a controller message while it has the
// keyboard, UIEdit tells the player's input that another listener took the action (as PC
// chat keeps typed keys from playing), which would keep the dialog's A and B from working.
class NameField : public UIEdit {
public:
    NameField(const EditBoxCreationParams & tParams) : UIEdit(tParams, NULL) {}
    virtual BOOL HandleMessage(const UIMsg & msg, const uintptr dwParam)
    {
        if (msg == UI_INPUT)
        {
            const InputMsg eInputMsg = ((const BufferedInput *)dwParam)->eInputMsg;
            if (eInputMsg >= INPUTMSG_BUTTONDOWNONCE && eInputMsg <= INPUTMSG_GESTURE_END)
            {
                return FALSE;
            }
        }
        return UIEdit::HandleMessage(msg, dwParam);
    }
};

bool Trace()
{
    static bool trace = getenv("D3_NAME_ENTRY_TRACE") != NULL;
    return trace;
}

bool Unattended()
{
    const char * const kVars[] = {"D3_HERO_NAME", "D3_HEADLESS", "D3_INPUT_SCRIPT", "D3_MOUSE_SCRIPT"};
    for (const char * v : kVars)
    {
        const char * value = getenv(v);
        if (value && *value)
        {
            return true;
        }
    }
    return false;
}

bool EditExists()
{
    return g.idEdit != GetUIIDNone() && UI_TestID(g.idEdit);
}

void ReadField()
{
    if (g.secret)
    {
        g.text = g.secretText;
        return;
    }
    if (EditExists())
    {
        CRefString sText(UI_GetEditFromID(g.idEdit).GetText().GetText());
        g.text = sText.str();
    }
}

void Finish(bool accepted)
{
    if (!g.open)
    {
        return;
    }
    if (accepted)
    {
        ReadField();
    }
    g.open = false;
    g.idEdit = GetUIIDNone();
    d3_text_capture(0);
    if (Trace())
    {
        fprintf(stderr, "name entry: %s \"%s\"\n", accepted ? "accepted" : "cancelled", g.text.c_str());
    }
    if (g.done)
    {
        void (*done)(bool, const char *) = g.done;
        const std::string text = accepted ? g.text : std::string();
        g.done = NULL;
        g.secretText.assign(g.secretText.size(), '\0');
        g.secretText.clear();
        done(accepted, text.c_str());
        return;
    }
    Console::Utilities::D3ModNameEntryDeliver(g.cb, accepted ? TRUE : FALSE, accepted ? g.text.c_str() : "");
}

void OnOk(const UIID &)
{
    Finish(true);
}

void OnCancel(const UIID &)
{
    Finish(false);
}

void SendKey(Key eKey)
{
    BufferedInput tInput;
    tInput.eInputMsg = INPUTMSG_KEYDOWN;
    tInput.tBufKeyData.wPlatformKey = 0;
    tInput.tBufKeyData.eKey = eKey;
    tInput.tBufKeyData.bExactMatch = TRUE;
    UI_SendMessage(g.idEdit, UI_INPUT, (uintptr)&tInput);
}

// One character at a time: the game's character message holds one UTF-8 sequence.
void SendText(const char * utf8)
{
    for (const unsigned char * p = (const unsigned char *)utf8; *p;)
    {
        int n = *p < 0x80 ? 1 : *p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4;
        BufferedInput tInput;
        tInput.eInputMsg = INPUTMSG_CHARACTER;
        memset(tInput.tBufCharData.szUTF8, 0, sizeof(tInput.tBufCharData.szUTF8));
        for (int i = 0; i < n && p[i]; i++)
        {
            tInput.tBufCharData.szUTF8[i] = (CHAR)p[i];
        }
        UI_SendMessage(g.idEdit, UI_INPUT, (uintptr)&tInput);
        for (int i = 0; i < n && *p; i++)
        {
            p++;
        }
    }
}

}  // namespace

namespace Console { namespace Utilities {

// ShowKeyboardForUser's replacement (UtilitiesNX64.cpp, patched). FALSE leaves the
// request to the original code.
BOOL D3ModNameEntryShow(int32 nUserIndex, LPCSTR szDefaultText, LPCSTR szDialogTitle, LPCSTR szDialogMessage,
                        uint32 dwMaxTextLength, const StringInputCallback & cb)
{
    if (Unattended() || g.open)
    {
        return FALSE;
    }
    g.done = NULL;
    g.secret = false;
    NotificationCreationParams tParams;
    tParams.nControllerIndex = nUserIndex;
    tParams.uszTitle = szDialogTitle;
    tParams.uszMessage = szDialogMessage;
    tParams.tCallbacks.pfnOnClickOkButton = OnlineService::internal::function_bind_0_1<void, const UIID &, &OnOk>();
    tParams.tCallbacks.pfnOnClickCancelButton = OnlineService::internal::function_bind_0_1<void, const UIID &, &OnCancel>();

    g.open = true;
    g.focused = false;
    g.idEdit = GetUIIDNone();
    g.initial = szDefaultText ? szDefaultText : "";
    g.text = g.initial;
    g.maxChars = dwMaxTextLength > 0 && dwMaxTextLength < 1024 ? (int)dwMaxTextLength : 1024;
    g.cb = cb;
    // With no other dialog up the game builds this one before returning its id, so the
    // field is added on the strength of g.asking.
    g.id = INVALID_MODAL_NOTIFICATION_ID;
    g.asking = true;
    g.id = ::Console::Screens::GetModalNotificationManager().SetOkCancelNotification(tParams);
    g.asking = false;
    d3_text_capture(1);
    if (Trace())
    {
        fprintf(stderr, "name entry: asking \"%s\" (\"%s\", up to %d)\n", szDialogTitle, g.initial.c_str(), g.maxChars);
    }
    return TRUE;
}

}}  // namespace Console::Utilities

// Asks for text in the same dialog; done gets the answer (accepted, and the text) once the
// player answers. secret: shown as stars. False when a dialog of this kind is already up.
bool D3TextPromptShow(int32 nUserIndex, const char * szTitle, const char * szMessage, const char * szInitial, int nMaxChars,
                      bool bSecret, void (*done)(bool accepted, const char * text))
{
    if (g.open)
    {
        return false;
    }
    g.done = done;
    g.secret = bSecret;
    g.secretText.clear();
    Console::Utilities::StringInputCallback none;
    Console::Utilities::D3ModNameEntryShow(nUserIndex, bSecret ? "" : szInitial, szTitle, szMessage, (uint32)nMaxChars, none);
    // D3ModNameEntryShow cleared these for the game's own requests; set them again.
    g.done = done;
    g.secret = bSecret;
    return g.open;
}

// Another mod's work while a console dialog is up (online_menu.cpp sets it).
void (*g_d3ModalUpdateHook)() = NULL;

// Called by ConsoleModalNotificationManager::CreateModalNotification (patched) once the
// dialog's texts are set and before its frame is fitted to the content: adds the text
// field to the content's stack, under the message.
void D3ModNameEntryDecorate(ModalNotificationId id, UIStackPanel & tContent, UIText & tMessage)
{
    if (!g.open || !(g.asking || id == g.id))
    {
        return;
    }
    Vector2D vecMessageTL, vecMessageDim;
    tMessage.GetRelativePosition(vecMessageTL, vecMessageDim);
    const float flFieldHeight = (float)tMessage.GetFontSize() * 2.4f;
    // The field goes straight after the message; the dialog grows by its height (its
    // frame is fitted to the content after this, and the buttons follow the frame).
    const UIControlItemArray & children = tContent.GetChildList();
    int32 nAfterMessage = (int32)children.size();
    for (uint32 i = 0; i < children.size(); i++)
    {
        if (children[i].id == tMessage.GetID())
        {
            nAfterMessage = (int32)i + 1;
        }
    }

    UIID idEdit;
    idEdit.SetFromParent(tContent.GetID(), "D3NameEntry");
    EditBoxCreationParams tParams(UIT_EDIT, idEdit, tContent.GetID());
    tParams.snoFont = tMessage.GetFont();
    tParams.nFontSize = tMessage.GetFontSize();
    tParams.nFontSizeFallback = tParams.nFontSize;
    tParams.eJustifyHorizontal = UIJH_CENTER;
    tParams.nMaxAllowedCharacters = g.maxChars;
    tParams.dwFlags |= 1 << UIWINDOW_CENTER_IN_STACK_BIT;
    tParams.vecTL = Vector2D(0.0f, 0.0f);
    tParams.vecDim = Vector2D(vecMessageDim.x * 0.6f, flFieldHeight);
    tParams.snoCursorAnim = SNOName(ANIMATION2D_SNO, "EditBoxCursor").snoHandle;  // the PC's caret
    UIEdit * ptEdit = new NameField(tParams);
    tContent.InsertChild(idEdit, nAfterMessage);
    ptEdit->PostCreate();
    ptEdit->SetText(g.initial.c_str(), TRUE);
    tContent.RecalculateLayout(0);
    g.idEdit = idEdit;
}

// Called every frame the console dialog is up (ConsoleModalNotification_OnUpdate, patched).
void D3ModNameEntryUpdate()
{
    if (g_d3ModalUpdateHook)
    {
        g_d3ModalUpdateHook();
    }
    if (!g.open)
    {
        return;
    }
    d3_text_event events[32];
    ConsoleModalNotificationManager & tManager = ::Console::Screens::GetModalNotificationManager();
    if (tManager.GetCurrentlyShowingNotification() != g.id)
    {
        d3_text_take(events, 32);   // typed at another dialog
        return;
    }
    // Without the field (it could not be added), Return and Escape still answer.
    const bool fField = EditExists();
    if (fField && UI_GetKeyboardFocus() != g.idEdit)
    {
        UI_SetKeyboardFocus(g.idEdit);
        if (!g.focused)
        {
            g.focused = true;
            SendKey(KEY_END);
        }
    }
    int n = d3_text_take(events, 32);
    for (int i = 0; i < n && g.open; i++)
    {
        if (!fField && events[i].key != D3_TEXT_RETURN && events[i].key != D3_TEXT_ESCAPE)
        {
            continue;
        }
        if (g.secret)
        {
            // Stars in the field, the text kept here; only typing, Backspace, Return and Escape.
            if (events[i].key == D3_TEXT_CHARACTERS)
            {
                for (const unsigned char * p = (const unsigned char *)events[i].utf8; *p;)
                {
                    int n = *p < 0x80 ? 1 : *p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4;
                    if ((int)g.secretText.size() + n <= g.maxChars)
                    {
                        for (int k = 0; k < n && p[k]; k++)
                        {
                            g.secretText += (char)p[k];
                        }
                        SendText("*");
                    }
                    for (int k = 0; k < n && *p; k++)
                    {
                        p++;
                    }
                }
                continue;
            }
            if (events[i].key == D3_TEXT_BACKSPACE)
            {
                if (!g.secretText.empty())
                {
                    size_t at = g.secretText.size() - 1;
                    while (at > 0 && ((unsigned char)g.secretText[at] & 0xc0) == 0x80)
                    {
                        at--;
                    }
                    g.secretText.erase(at);
                    SendKey(KEY_END);
                    SendKey(KEY_BACK);
                }
                continue;
            }
            if (events[i].key != D3_TEXT_RETURN && events[i].key != D3_TEXT_ESCAPE)
            {
                continue;
            }
        }
        switch (events[i].key)
        {
        case D3_TEXT_CHARACTERS: SendText(events[i].utf8); break;
        case D3_TEXT_BACKSPACE: SendKey(KEY_BACK); break;
        case D3_TEXT_DELETE: SendKey(KEY_DELETE); break;
        case D3_TEXT_LEFT: SendKey(KEY_LEFT); break;
        case D3_TEXT_RIGHT: SendKey(KEY_RIGHT); break;
        case D3_TEXT_HOME: SendKey(KEY_HOME); break;
        case D3_TEXT_END: SendKey(KEY_END); break;
        case D3_TEXT_RETURN:
            ReadField();
            ConsoleModalNotificationManager::ConsoleModalNotification_OnClick_OkButton(g.idEdit, 0);
            break;
        case D3_TEXT_ESCAPE:
            ConsoleModalNotificationManager::ConsoleModalNotification_OnClick_CancelButton(g.idEdit, 0);
            break;
        }
    }
    if (g.open)
    {
        ReadField();
    }
}
