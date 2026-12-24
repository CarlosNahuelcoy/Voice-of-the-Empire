"""Writes the page texts (Steam Workshop, Nexus Mods, GitHub README) from one source, so that they never disagree.
Usage: python tools/make_descriptions.py"""
import os
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = 'https://github.com/CarlosNahuelcoy/Voice-of-the-Empire'; REL = REPO + '/releases/latest'
EN = dict(
 story='''Empires in Stellaris last for centuries. Rulers die, borders move, and the friend who signed your first treaty may be the one who comes for your capital two hundred years later.

Every great ruler needs someone at their side through all of that.

Voice of the Empire gives you an adviser. They know your worlds, your fleets and your enemies. You talk to them in your own words, and they answer in character.

Dreaming of conquest? They'll size up your neighbours, tell you when to strike, and tell you when it would be suicide.
Prefer treaties to battleships? They'll help you choose whom to befriend and what to offer.
Lost in the technology cards? They'll show you the road to the one you want, step by step.

They'll be there for your first colony and for your worst defeat. And if one day the whole galaxy bows to you, they'll have seen every step of the way.''',
 askt='Things you can ask', ask=['How are we doing?', 'I want battleships. What do I have to research first?', 'Thegglan III has fallen. Can we take it back?', 'I\'m new. What is unity for?', 'From now on we are a peaceful trading empire. Remember it.'],
 whot='Who will it be?', who='''You choose. There are more than 300 portraits: a reptilian who has all the time in the world, an old lithoid of few words, a machine that thinks in margins of error. Give them a name, or write their personality yourself. A grumpy pirate who calls you captain works very well.

Your ethics, origin, civics and government shape them too. A fanatic militarist's adviser doesn't talk like a pacifist's.

They remember your goals and what you've talked about, separately for each campaign. Now and then they'll come to you on their own, with a small notice on the adviser button. You decide how often and about what, or switch it off.

They only know what you could know. If you have no intel on an empire, they'll say so.''',
 inst='How to install', steam='This mod needs a small program that Steam can\'t install for you. It takes two minutes:',
 steps=['Subscribe to the mod.', 'Download the "companion" zip from GitHub: @REL@', 'Close the game, open the zip and copy what is inside "1 - Stellaris game folder" next to stellaris.exe. (Steam > right click on Stellaris > Manage > Browse local files.)', 'Turn the mod on in the launcher and press the adviser button in the bottom bar.'],
 nsteps=['Use the manual download of the "full" zip. Vortex has no official support for Stellaris and the files go in two different folders.', 'Close the game and copy what is inside "1 - Stellaris game folder" next to stellaris.exe.', 'Copy what is inside "2 - Documents mod folder" to Documents\\Paradox Interactive\\Stellaris\\mod', 'Turn the mod on in the launcher and press the adviser button in the bottom bar.'],
 nnote='Already subscribed on the Workshop? Then you only need the "companion" zip and you can skip step 3.',
 ait='The AI', ai='Player2 is the default: you sign in and play, no keys needed. You can also use OpenRouter, OpenAI, Gemini or Groq with your own key, or a model on your PC through Ollama or LM Studio. Each provider sets its own prices and limits.',
 avt='Will my antivirus complain?', av='''It might, so here is what the files do. The game loads version.dll when it starts. That file reads the lines the mod writes in the game's log, talks to the AI you chose and runs the mod's own scripts through the game's console command. vote_overlay.exe draws the adviser's window. Your saves and the game's files are left alone.

Neither file is signed, because a certificate costs hundreds of dollars a year, and some antivirus programs distrust any unsigned DLL sitting next to a game. The source code is on GitHub for anyone to read, and each release lists the SHA-256 of its files so you can check that your copy is the original.''',
 prt='What leaves your computer', pr='Your messages, the recent conversation and a summary of your campaign go to the AI provider you chose. A picture of the game goes only if you press "My screen" or turn that on for every message. While you use Player2, the mod also tells it once a minute that it is still running. With a model on your own PC, everything stays there. I don\'t collect anything.',
 cot='Before you ask', co=['Made for Stellaris 4.6 on Windows. You can add it to a campaign you have already started.', 'It gets along with mods that change the bottom bar, such as UI Overhaul Dynamic.', 'I haven\'t tested multiplayer or Ironman.', 'The window is in English and Spanish. Your adviser answers in the language you write in, as long as your AI model speaks it.', 'It\'s an AI. Sometimes it will be wrong, like any adviser.', 'I made this mod with the help of AI.'],
 end='If something breaks, tell me and attach the bridge.log file from Documents\\Paradox Interactive\\Stellaris\\voice_of_the_empire. It has no keys in it.',
 legal='Unofficial mod. Stellaris and its artwork belong to Paradox Interactive.')
ES = dict(
 story='''En Stellaris los imperios duran siglos. Los gobernantes mueren, las fronteras se mueven, y el amigo que firmó tu primer tratado puede ser quien venga a por tu capital doscientos años después.

Todo gran líder necesita a alguien a su lado durante todo ese tiempo.

Voice of the Empire te da un consejero. Conoce tus mundos, tus flotas y a tus enemigos. Le hablas con tus propias palabras y te responde como el personaje que es.

¿Sueñas con conquistar? Medirá a tus vecinos, te dirá cuándo golpear y te avisará cuando sea un suicidio.
¿Prefieres los tratados a los acorazados? Te ayudará a elegir de quién hacerte amigo y qué ofrecerle.
¿Te pierdes con las cartas de tecnología? Te enseñará el camino hasta la que quieres, paso a paso.

Estará contigo en tu primera colonia y en tu peor derrota. Y si un día la galaxia entera se inclina ante ti, habrá sido testigo de cada paso.''',
 askt='Cosas que puedes preguntarle', ask=['¿Qué tal vamos?', 'Quiero acorazados. ¿Qué tengo que investigar antes?', 'Hemos perdido Thegglan III. ¿Podemos recuperarla?', 'Soy nuevo. ¿Para qué sirve la unidad?', 'A partir de ahora somos un imperio pacífico y comerciante. Recuérdalo.'],
 whot='¿Quién será?', who='''Tú eliges. Hay más de 300 retratos: un reptiliano que tiene todo el tiempo del mundo, un viejo litoide de pocas palabras, una máquina que piensa en márgenes de error. Ponle nombre, o escribe tú su personalidad. Un pirata gruñón que te llame capitán funciona muy bien.

También lo moldean tus éticas, tu origen, tus cívicos y tu gobierno. El consejero de un militarista fanático no habla como el de un pacifista.

Recuerda tus metas y lo que habéis hablado, por separado en cada partida. De vez en cuando vendrá él a buscarte, con un pequeño aviso en su botón. Tú decides cada cuánto y sobre qué temas, o lo apagas.

Solo sabe lo que tú podrías saber. Si no tienes información de un imperio, te lo dirá.''',
 inst='Cómo se instala', steam='Este mod necesita un pequeño programa que Steam no puede instalar por ti. Son dos minutos:',
 steps=['Suscríbete al mod.', 'Descarga el zip «companion» desde GitHub: @REL@', 'Cierra el juego, abre el zip y copia lo que hay en «1 - Stellaris game folder» junto a stellaris.exe. (Steam > clic derecho en Stellaris > Administrar > Ver archivos locales.)', 'Activa el mod en el launcher y pulsa el botón del consejero en la barra inferior.'],
 nsteps=['Usa la descarga manual del zip «full». Vortex no admite Stellaris de forma oficial y los archivos van en dos carpetas distintas.', 'Cierra el juego y copia lo que hay en «1 - Stellaris game folder» junto a stellaris.exe.', 'Copia lo que hay en «2 - Documents mod folder» en Documentos\\Paradox Interactive\\Stellaris\\mod', 'Activa el mod en el launcher y pulsa el botón del consejero en la barra inferior.'],
 nnote='¿Ya estás suscrito en Workshop? Entonces te basta con el zip «companion» y puedes saltarte el paso 3.',
 ait='La IA', ai='Viene puesto Player2: inicias sesión y juegas, sin claves. También puedes usar OpenRouter, OpenAI, Gemini o Groq con tu propia clave, o un modelo en tu PC con Ollama o LM Studio. Cada proveedor tiene sus precios y sus límites.',
 avt='¿Protestará mi antivirus?', av='''Puede que sí, así que te cuento qué hace cada archivo. El juego carga version.dll al arrancar. Ese archivo lee las líneas que el mod escribe en el registro del juego, habla con la IA que elegiste y ejecuta los scripts del propio mod mediante el comando de consola del juego. vote_overlay.exe dibuja la ventana del consejero. No tocan tus partidas guardadas ni los archivos del juego.

Ninguno de los dos está firmado, porque un certificado cuesta cientos de dólares al año, y algunos antivirus desconfían de cualquier DLL sin firmar que esté junto a un juego. El código está en GitHub para quien quiera leerlo, y cada versión publica la huella SHA-256 de sus archivos para que compruebes que tu copia es la original.''',
 prt='Qué sale de tu ordenador', pr='Tus mensajes, la conversación reciente y un resumen de la partida van al proveedor de IA que elijas. La imagen del juego se envía solo si pulsas «Mi pantalla» o lo activas para todos los mensajes. Mientras usas Player2, el mod también le indica una vez por minuto que sigue en marcha. Con un modelo en tu PC, todo se queda ahí. Yo no recojo nada.',
 cot='Antes de que preguntes', co=['Hecho para Stellaris 4.6 en Windows. Puedes añadirlo a una partida ya empezada.', 'Se lleva bien con los mods que cambian la barra inferior, como UI Overhaul Dynamic.', 'No he probado el multijugador ni el modo Hombre de hierro.', 'La ventana está en español e inglés. Tu consejero responde en el idioma en que le escribas, si tu modelo de IA lo habla.', 'Es una IA. A veces se equivocará, como cualquier consejero.', 'Hice este mod con ayuda de IA.'],
 end='Si algo falla, cuéntamelo y adjunta el archivo bridge.log de Documentos\\Paradox Interactive\\Stellaris\\voice_of_the_empire. No contiene claves.',
 legal='Mod no oficial. Stellaris y sus imágenes pertenecen a Paradox Interactive.')

def page(d, H, UL, OL, link, kind):
    first = {'steam': d['steam'] + '\n' + OL(d['steps']), 'nexus': OL(d['nsteps']) + d['nnote'] + '\n', 'git': OL([d['nsteps'][1], d['nsteps'][2]] + [d['nsteps'][3]]) + d['nnote'].replace('3', '2') + '\n'}[kind]
    quotes = UL(['“%s”' % q if d is EN else '«%s»' % q for q in d['ask']])
    t = d['story'] + '\n\n' + H(d['askt']) + quotes + '\n' + H(d['whot']) + d['who'] + '\n\n' + H(d['inst']) + first + '\n' + H(d['ait']) + d['ai'] + '\n\n' + H(d['avt']) + d['av'] + ('' if kind == 'git' else '\n' + link(REPO)) + '\n\n' + H(d['prt']) + d['pr'] + '\n\n' + H(d['cot']) + UL(d['co']) + '\n' + d['end'] + '\n\n' + d['legal'] + '\n'
    return t.replace('@REL@', link(REL))
bb = lambda v: '[list]\n' + ''.join('[*]%s\n' % x for x in v) + '[/list]\n'
def write(n, t): open(os.path.join(R, n), 'w', encoding='utf-8', newline='\n').write(t); print(n, len(t), 'characters', len(t.encode()), 'bytes')
steam = lambda d: page(d, lambda t: '[h1]%s[/h1]\n' % t, bb, lambda v: '[olist]\n' + ''.join('[*]%s\n' % x for x in v) + '[/olist]\n', lambda u: u, 'steam')
nexus = lambda d: page(d, lambda t: '[size=4][b]%s[/b][/size]\n' % t, bb, lambda v: '[list=1]\n' + ''.join('[*]%s\n' % x for x in v) + '[/list]\n', lambda u: '[url=%s]%s[/url]' % (u, u), 'nexus')
git = lambda d: page(d, lambda t: '## %s\n\n' % t, lambda v: ''.join('- %s\n' % x for x in v), lambda v: ''.join('%d. %s\n' % (i + 1, x) for i, x in enumerate(v)), lambda u: '<%s>' % u, 'git')
write('publish/workshop_description_en.txt', steam(EN)); write('publish/workshop_description_es.txt', steam(ES))
write('publish/nexus_description.txt', nexus(EN) + '\n[line]\n\n[center][size=5][b]Español[/b][/size][/center]\n\n' + nexus(ES))
write('publish/nexus_summary.txt', 'Every great ruler needs a loyal adviser. Talk to yours in your own words: they know your worlds, your wars and your enemies, help you decide, remember your goals and stay with you for the centuries your empire lasts. Powered by the AI you choose.\n')
dl = '### [⬇ Download](%s)\n\n' % REL
build = '''## Building it

You need Visual Studio 2022 with C++, Python 3 with Pillow and numpy, and your own copy of Stellaris.

1. `native/build.bat` builds `version.dll` and `vote_overlay.exe`.
2. `python tools/gen_portraits.py <Stellaris folder> native/vote_ui/portraits` draws the portraits from your copy of the game. They aren't in this repository because the artwork is Paradox's.
3. `python tools/gen_report.py <Stellaris folder> mod/voice_of_the_empire` rewrites the event that tells the adviser how the empire is doing.
4. `python tools/make_packages.py` makes the zips.

| Folder | What is in it |
| --- | --- |
| `mod/` | The Stellaris mod: button, events, texts in ten languages |
| `native/` | The DLL (`vote_bridge`, `vote_brain`, `vote_llm`...) and the window (`vote_overlay.cpp`, `vote_ui/`) |
| `tools/` | Generators and packaging |
| `publish/` | Page texts and the instructions that go in the zips |

## License

MIT with Player2 integration requirements, see [LICENSE](LICENSE). The WebView2 loader is Microsoft's, under [its own license](native/third_party/webview2/LICENSE.txt).
'''
write('README.md', '# Voice of the Empire\n\n![Voice of the Empire](publish/banner.png)\n\n' + dl + '[Leer en español](README.es.md)\n\n' + git(EN) + '\n' + build)
write('README.es.md', '# Voice of the Empire (Voz del Imperio)\n\n![Voice of the Empire](publish/banner.png)\n\n' + dl.replace('Download', 'Descargar') + '[Read in English](README.md)\n\n' + git(ES))
