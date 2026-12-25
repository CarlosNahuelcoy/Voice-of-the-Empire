# Voice of the Empire

![Voice of the Empire](publish/banner.png)

### [⬇ Download](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest)

Also on [Steam Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=3862984641) and [Nexus Mods](https://www.nexusmods.com/stellaris/mods/227).

[Leer en español](README.es.md)

I always play Stellaris as a space conqueror, and every conqueror needs a loyal adviser. You probably won't listen to them, but they'll be there anyway, through all your victories, your revenges and your war games.

So I made one. The mod adds a button to the bottom bar that opens a chat with your adviser. Write whatever you want and they answer in character, knowing how your empire is doing: planets, fleets, economy, technologies, wars and neighbours.

| | |
|---|---|
| [![Talking to the adviser](publish/screenshots/1-conversation.jpg)](publish/screenshots/1-conversation.jpg) | [![Asking for advice](publish/screenshots/2-advice.jpg)](publish/screenshots/2-advice.jpg) |
| [![Choosing a portrait](publish/screenshots/3-choose-your-adviser.jpg)](publish/screenshots/3-choose-your-adviser.jpg) | [![Choosing the AI](publish/screenshots/4-settings.jpg)](publish/screenshots/4-settings.jpg) |

## What you can use them for

- Asking about your campaign or about how the game works.
- Finding out which technologies you need before the one you want.
- Checking whether you can beat a neighbour before you declare war (and then declaring it anyway).
- Telling them your plans. They remember them, along with what you've talked about, separately for each campaign.
- Showing them your screen, if your AI model can see images.

From time to time they also speak up on their own, with a small notice on the button. You choose how often and about what, or turn it off.

They only know what you could know. If you have no intel on an empire, they'll tell you.

## Your adviser

There are more than 300 portraits to choose from. You can give them a name and write their personality yourself. Your ethics, civics, origin and government also change the way they talk.

## How to install

Everything is in the zip: the mod, the program for the chat and an installer.

1. Download the zip that ends in "full" from the [latest release](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest). Don't use Vortex, because the files go in two different folders.
2. Close the game and extract the whole zip into any folder.
3. Double click "Install". It finds Stellaris and copies everything.
4. Turn the mod on in the launcher, start a campaign and press the adviser button in the bottom bar.

To update, do the same with the new zip. If you're subscribed on the [Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=3862984641), the smaller "companion" zip is enough.

Windows may ask you to confirm "Install" because it comes from the internet. It's a text script, so you can open it with Notepad and read it first. The zip also has an "Uninstall" and the steps to do it by hand.

## The AI

The adviser needs an AI service. Player2 is the default: you sign in and play. You can also use OpenRouter, OpenAI, Gemini or Groq with your own key, or a model on your PC with Ollama or LM Studio. Each service has its own prices and limits.

## If your antivirus complains

The mod uses a DLL (version.dll) and a program (vote_overlay.exe), and they aren't signed because a certificate costs hundreds of dollars a year. Some antivirus programs distrust that.

version.dll is loaded by the game. It reads what the mod writes in the game's log, talks to the AI and runs the mod's scripts through the game's console. vote_overlay.exe draws the chat window. They don't touch your saves or the game's files.

All the code is here. Each release lists the SHA-256 of its files, and you can also make them yourself: [Build it yourself](#build-it-yourself)

## What is sent to the AI

Your messages, the recent conversation and a summary of your campaign go to the service you chose. Your screen is sent only if you press "My screen" or turn it on for every message. F12 with the chat open, or its camera button, saves a photo of the game with the chat in Pictures\Voice of the Empire, and it stays on your PC. With Player2, the mod also tells it once a minute that it is still running. With a model on your PC, nothing leaves it. I don't collect anything.

## Good to know

- For Stellaris 4.6 on Windows. It works with campaigns you have already started.
- It works with UI Overhaul Dynamic.
- I haven't tested multiplayer or Ironman.
- The window is in English and Spanish. The adviser answers in the language you write in, if your AI model speaks it.
- The adviser gets things wrong sometimes.

If something fails, open an issue and attach the bridge.log file. It's in Documents\Paradox Interactive\Stellaris\voice_of_the_empire and has no keys in it.

## Build it yourself

If you don't want to use my DLL, make your own. You don't need to know how to program:

1. Install [Visual Studio 2022](https://visualstudio.microsoft.com/downloads/) (Community or Build Tools, both free) and tick "Desktop development with C++".
2. On this page, press Code > Download ZIP and extract it.
3. Open the `native` folder and double click `build.bat`. In about a minute you'll have `version.dll` and `vote_overlay.exe` in `native/build`.
4. From the [latest release](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest), download the "build-it-yourself" zip. It has everything except those two files.
5. Extract it, put your two files in "1 - Stellaris game folder", close the game and double click "Install".

Your files won't have the same SHA-256 as mine, because each build stores its own date and compiler version.

## For modders

To make the packages from scratch you also need Python 3 with Pillow and numpy, and your own copy of Stellaris.

1. `python tools/gen_portraits.py <Stellaris folder> native/vote_ui/portraits` draws the portraits from your copy of the game. They aren't in this repository because the artwork is Paradox's.
2. `python tools/gen_report.py <Stellaris folder> mod/voice_of_the_empire` rewrites the event that tells the adviser how the empire is doing.
3. `python tools/make_packages.py` makes the zips, after `native/build.bat`.

| Folder | What is in it |
| --- | --- |
| `mod/` | The Stellaris mod: button, events, texts in ten languages |
| `native/` | The DLL (`vote_bridge`, `vote_brain`, `vote_llm`...) and the window (`vote_overlay.cpp`, `vote_ui/`) |
| `tools/` | Generators and packaging |
| `publish/` | Page texts and the instructions that go in the zips |

## License

MIT with Player2 integration requirements, see [LICENSE](LICENSE). The WebView2 loader is Microsoft's, under [its own license](native/third_party/webview2/LICENSE.txt).
