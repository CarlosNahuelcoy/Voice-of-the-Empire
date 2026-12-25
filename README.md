# Voice of the Empire

![Voice of the Empire](publish/banner.png)

### [⬇ Download](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest)

[Leer en español](README.es.md)

Empires in Stellaris last for centuries. Rulers die, borders move, and the friend who signed your first treaty may be the one who comes for your capital two hundred years later.

Every great ruler needs someone at their side through all of that.

Voice of the Empire gives you an adviser. They know your worlds, your fleets and your enemies. You talk to them in your own words, and they answer in character.

Dreaming of conquest? They'll size up your neighbours, tell you when to strike, and tell you when it would be suicide.
Prefer treaties to battleships? They'll help you choose whom to befriend and what to offer.
Lost in the technology cards? They'll show you the road to the one you want, step by step.

They'll be there for your first colony and for your worst defeat. And if one day the whole galaxy bows to you, they'll have seen every step of the way.

| | |
|---|---|
| [![Talking to the adviser](publish/screenshots/1-conversation.jpg)](publish/screenshots/1-conversation.jpg) | [![Asking for advice](publish/screenshots/2-advice.jpg)](publish/screenshots/2-advice.jpg) |
| [![Choosing a portrait](publish/screenshots/3-choose-your-adviser.jpg)](publish/screenshots/3-choose-your-adviser.jpg) | [![Choosing the AI](publish/screenshots/4-settings.jpg)](publish/screenshots/4-settings.jpg) |

## Things you can ask

- “How are we doing?”
- “I want battleships. What do I have to research first?”
- “Thegglan III has fallen. Can we take it back?”
- “I'm new. What is unity for?”
- “From now on we are a peaceful trading empire. Remember it.”

## Who will it be?

You choose. There are more than 300 portraits: a reptilian who has all the time in the world, an old lithoid of few words, a machine that thinks in margins of error. Give them a name, or write their personality yourself. A grumpy pirate who calls you captain works very well.

Your ethics, origin, civics and government shape them too. A fanatic militarist's adviser doesn't talk like a pacifist's.

They remember your goals and what you've talked about, separately for each campaign. Now and then they'll come to you on their own, with a small notice on the adviser button. You decide how often and about what, or switch it off.

They only know what you could know. If you have no intel on an empire, they'll say so.

## How to install

1. Download the "full" zip (manual download: Vortex has no official support for Stellaris).
2. Close the game, extract the zip and double click "Install". It finds Stellaris and copies everything for you.
3. Turn the mod on in the launcher and press the adviser button in the bottom bar.
Already subscribed on the Workshop? Then the smaller "companion" zip is enough.

Windows may ask you to confirm "Install" because it comes from the internet. It is a plain text script, so you can read it first. The zip also has an "Uninstall" and the steps to do it by hand.

## The AI

Player2 is the default: you sign in and play, no keys needed. You can also use OpenRouter, OpenAI, Gemini or Groq with your own key, or a model on your PC through Ollama or LM Studio. Each provider sets its own prices and limits.

## Will Windows or my antivirus complain?

They might. Windows is wary of any DLL that comes from the internet, so here is what the files do. The game loads version.dll when it starts. That file reads the lines the mod writes in the game's log, talks to the AI you chose and runs the mod's own scripts through the game's console command. vote_overlay.exe draws the adviser's window. Your saves and the game's files are left alone.

Neither file is signed, because a certificate costs hundreds of dollars a year, and some antivirus programs distrust any unsigned DLL sitting next to a game.

That's why all the code is public: anyone can read it and see what it does. Each release lists the SHA-256 of its files, so you can check that your copy is the original. And if you'd rather not download the DLL at all, you can build it yourself from the source, step by step here: [Build it yourself](#build-it-yourself)

## What leaves your computer

Your messages, the recent conversation and a summary of your campaign go to the AI provider you chose. A picture of the game goes only if you press "My screen" or turn that on for every message. F12 with the chat open, or its camera button, saves a photo of the game with the chat in Pictures\Voice of the Empire, and it stays on your PC. While you use Player2, the mod also tells it once a minute that it is still running. With a model on your own PC, everything stays there. I don't collect anything.

## Before you ask

- Made for Stellaris 4.6 on Windows. You can add it to a campaign you have already started.
- It gets along with mods that change the bottom bar, such as UI Overhaul Dynamic.
- I haven't tested multiplayer or Ironman.
- The window is in English and Spanish. Your adviser answers in the language you write in, as long as your AI model speaks it.
- It's an AI. Sometimes it will be wrong, like any adviser.
- I made this mod with the help of AI.

If something breaks, tell me and attach the bridge.log file from Documents\Paradox Interactive\Stellaris\voice_of_the_empire. It has no keys in it.

Unofficial mod. Stellaris and its artwork belong to Paradox Interactive.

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
