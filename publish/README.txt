VOICE OF THE EMPIRE - an AI adviser for Stellaris (4.6.x, Windows)
==================================================================

INSTALL
1. Close Stellaris.
2. Extract the whole zip into any folder.
3. Double click Install. It finds the game, copies the files and tells you when it is done. Windows may ask you to
   confirm because the file comes from the internet. It is a plain text script: open it with Notepad to read it.
4. Start the launcher, add "Voice of the Empire" to your playset and play.
5. In a campaign, press the adviser button in the bottom bar.
To update, do the same with the new zip. You can delete the extracted folder afterwards.

INSTALL BY HAND (if you prefer; do not use Vortex, because the files go in two different folders)
1. Close Stellaris.
2. Open the folder "1 - Stellaris game folder" and copy everything inside it (version.dll, vote_overlay.exe,
   the vote_ui folder and the licence file) next to stellaris.exe.
   To find that folder: Steam > right click on Stellaris > Manage > Browse local files.
3. Only if you do NOT use the Steam Workshop version of the mod: open "2 - Documents mod folder" and copy
   everything inside it to   Documents\Paradox Interactive\Stellaris\mod

Do not use the Workshop version and the one in Documents at the same time.
If there is already a version.dll from another tool next to stellaris.exe, do not overwrite it (Install never does).

THE AI
The adviser needs an AI provider; choose it in the Settings tab of its window. Player2 is the default: if its app
is open it connects by itself, otherwise your browser opens once to sign in. You can also use OpenRouter, OpenAI,
Gemini or Groq with your own key, or a model on your own PC (Ollama or any OpenAI-compatible server). Their prices,
limits and terms are their own.

PRIVACY
Each time you write to the adviser, or it speaks on its own, the provider you chose receives your message, the recent
conversation and a summary of your campaign. A picture of the game window is sent only when you press "My screen",
or with every message if you choose that in Settings. While you use Player2, the mod also tells it once a
minute that it is still running. With a local model nothing leaves your PC. The mod has no
server and collects nothing. Your settings, conversations and API key are kept in
Documents\Paradox Interactive\Stellaris\voice_of_the_empire. The key is stored there as plain text: do not share
config.ini.

GOOD TO KNOW
- Single player. Multiplayer and Ironman have not been tested.
- It works with saves already begun. The answers come from an AI, which can be wrong.
- After a game update the adviser may stop answering until the mod is updated; the game itself is not changed.
- The window needs Microsoft Edge WebView2, already included in Windows 11 and in most Windows 10 computers:
  https://go.microsoft.com/fwlink/p/?LinkId=2124703
- If the window does not show, set the game to borderless window.
- For problems, look at bridge.log in the voice_of_the_empire folder above.

WHY MY ANTIVIRUS MAY WARN ME
The game loads version.dll when it starts. That file reads the lines the mod writes in the game's log, talks to the AI
you chose and runs the mod's own scripts through the game's console command. vote_overlay.exe draws the window. Your
saves and the game's own files are not touched. Neither file is signed, and some antivirus programs distrust any
unsigned DLL next to a game. The source code and the SHA-256 of each file are here, so that you can check your copy:
https://github.com/CarlosNahuelcoy/Voice-of-the-Empire
All the code is public. If you prefer not to use this DLL, that page explains how to build your own, step by step.
To see the SHA-256 of a file, in PowerShell:   Get-FileHash version.dll

UNINSTALL
Close the game and double click Uninstall. By hand: delete version.dll, vote_overlay.exe, vote_ui
and VoiceOfTheEmpire-LICENSES.txt from the game folder, and the mod.
Your conversations stay in the voice_of_the_empire folder; delete it too if you do not want them.

Unofficial mod, not made or endorsed by Paradox Interactive. Stellaris and its artwork belong to Paradox Interactive.
