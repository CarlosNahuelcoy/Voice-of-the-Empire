// Voice of the Empire - declaraciones compartidas entre los módulos de la DLL.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <string>
#include <vector>
#include <map>
#include <functional>

#define VOTE_BRIDGE_VERSION "0.9.3"

// ---- vote_bridge.cpp
void Log(const char* fmt, ...);
const std::wstring& VoteRoot();          // Documentos/Paradox Interactive/Stellaris/voice_of_the_empire
const std::wstring& StellarisUserDir();  // Documentos/Paradox Interactive/Stellaris
const std::wstring& GameDir();           // carpeta de stellaris.exe
// Encola un script de efectos para ejecutarlo en el hilo de la ventana del juego.
bool RunEffect(const std::string& script, const char* tag);
bool BridgeReady();
HWND GameWindow();
void Click_Down(int x, int y, int w, int h, bool chatOpen, ULONGLONG hiddenAt, ULONGLONG now);   // vote_click.cpp: clicks on the button that the game ignores
void Click_Up(int x, int y, int w, int h, ULONGLONG now);
bool Click_Answered(ULONGLONG now, double scale);
bool Click_Lost(ULONGLONG now);
bool Click_WasClosing();
double GuiScale();        // the game's interface scale
void KeepGameShown();   // the game must not minimize itself when the adviser window takes the keyboard

// ---- the adviser window: a separate program (vote_overlay.exe) driven by vote_ui.cpp
// Chat entry kinds: 0 = the ruler, 1 = the adviser, 2 = note (errors, "thinking...").
struct AdviserForm { std::string name; int persona = 0; std::string prompt; };
struct SettingsForm { std::string provider, model, key, url; bool proactive = true; int idle = 15; bool test = false; int chance = 0; std::string off, vision, sound; };
struct AdviserView { std::string name, info, prompt; int persona = 0; };
struct SettingsView { std::string provider, model, url, summary; bool proactive = true; int idle = 15, chance = 10; std::string off; bool seeAlways = false, sound = true; };   // off: subjects it keeps quiet about; seeAlways: the screen goes with each message
struct UiCallbacks {
    std::function<void(std::string, int)> onSend;   // text, and a picture of the game: 0 no, 1 shown by the player, 2 by itself
    std::function<void(bool)> onClear;   // true: the memory of this campaign too
    std::function<void(AdviserForm)> onSaveAdviser;
    std::function<void(SettingsForm)> onSaveSettings;
    std::function<void(std::string, std::string)> onSaveMemory;   // goals, notes, as edited by the player
    std::function<void(std::string)> onLook;      // portrait key picked in the gallery
    std::function<void(std::string)> onGender;    // male / female / indeterminable
    std::function<void(std::string)> onSpecies;   // ruler / other
    std::function<void(std::string)> onSpeciesName;   // free text shown and told as the species ("" = automatic)
    std::function<void()> onUndo;                 // back to the look it had when the window opened
    std::function<void()> onReopen;               // the window program was started again: fill the window and show it
};
void Ui_Start();
void Ui_SetCallbacks(const UiCallbacks& cb);
void Ui_Show(int page);                        // 0 conversation, 1 adviser, 2 settings
void Ui_Hide();
bool Ui_Visible();
int Ui_Generation();                           // grows each time the window program starts with an empty page
void Ui_KeepOpen();                            // a second click right after opening must not put it away
ULONGLONG Ui_HiddenAt();                       // when a click on the game last put it away (0: never)
void Ui_SetLabels(const std::string& you);
void Ui_SetChat(const std::vector<std::pair<int, std::string>>& entries);
void Ui_AddChat(int kind, const std::string& text);
void Ui_ReplaceLastChat(int kind, const std::string& text);
void Ui_SetAdviser(const AdviserView& a, bool refillForm);
void Ui_SetSettings(const SettingsView& s);
void Ui_SetMemory(const std::string& goals, const std::string& notes, bool refill);   // refill: even over unsaved edits
void Ui_SetStatus(int page, const std::string& text);
void Ui_SetGallery(const std::vector<std::pair<std::string, std::vector<std::string>>>& cats);
void Ui_SetLook(const std::string& portrait, const std::string& gender, const std::string& ownSpecies, const std::string& autoSpecies);

// ---- utilidades (vote_util.cpp)
std::string Narrow(const std::wstring& w);
std::wstring Widen(const std::string& s);
std::string ReadFileUtf8(const std::wstring& path);
bool WriteFileUtf8(const std::wstring& path, const std::string& data);
FILE* OpenShared(const std::wstring& path, const wchar_t* mode, int waitMs);   // waits a little if another program holds the file
void GuiPatch_Run();                                       // our button in the bottom bar of other mods
std::string GuiPatch_AddButton(const std::string& gui);
std::string Trim(const std::string& s);
std::string Lower(const std::string& s);          // minúsculas ASCII + vocales acentuadas UTF-8
std::vector<std::string> Split(const std::string& s, char sep);
std::string IniGet(const wchar_t* section, const wchar_t* key, const char* def);
void IniSet(const wchar_t* section, const wchar_t* key, const std::string& value);

// ---- localización del juego (vote_loc.cpp)
void Loc_Load(const std::string& language);   // "spanish", "english"...
std::string Loc(const std::string& key);      // "" si no existe
std::string LocOr(const std::string& key);    // la clave si no existe
std::string LocEn(const std::string& key);    // English text ("" if none): for the adviser's prompt
std::string LocEnName(const std::string& key, const char* prefix = nullptr);   // English name, or the key tidied
std::string GameLanguage();                   // lee settings.txt
// Texto para el jugador: inglés por defecto, español si el juego está en español.
std::string Tr(const char* en, const char* es);

// ---- LLM (vote_llm.cpp)
struct ChatMessage { std::string role, content, image; };   // image: JPEG in base64, or empty
struct LlmResult { bool ok = false; std::string text, error; int status = 0; bool imageIgnored = false; };
LlmResult Llm_Chat(const std::vector<ChatMessage>& messages, bool prose = true);   // prose: finish on a whole sentence
std::string Llm_Describe();                    // proveedor/modelo, para el log
std::string Llm_Setting(const char* what, const std::string& provider);   // model / api_key / base_url
std::string Llm_DefaultModel(const std::string& provider);
std::string JsonEscape(const std::string& s);
std::string Base64(const std::string& bytes);

// ---- búsqueda del campo de texto (vote_input.cpp)
void Input_Open(const std::string& mode);
void Input_Close();
bool Input_Take(std::string& text);            // texto escrito en el chat (sin el marcador)
bool Input_IsOpen(std::string* mode);
std::string Input_Get(const char* field);      // "chat", "name", "prompt"

// ---- cerebro (vote_brain.cpp)
void Brain_Start();
void Brain_OnLogLine(const std::string& line); // línea que empieza por "VOTE;"
bool Brain_OnEnter();                          // Enter en la ventana del juego; true = consumido

// ---- vote_bridge.cpp
void PostGameKey(UINT vk, UINT scan);          // pulsa y suelta una tecla en la ventana del juego
void ClickSendButton();                        // pulsa "Enviar" en la ventana de chat
void ClickGuiPoint(int dx, int dy);            // clic en un punto relativo al centro de la ventana (unidades GUI)
void PostBackspaces(int n);                    // borra n caracteres en el campo con foco
std::string Input_ConsumeChat(int* typed);
bool Input_ChatHasText();                      // hay texto sin enviar en un recuadro de chat     // lee y olvida el texto del chat sin cerrar la ventana
