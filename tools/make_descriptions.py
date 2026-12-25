"""Writes the page texts for the Steam Workshop and Nexus Mods from one source, so that they never disagree.
The READMEs are edited by hand. Usage: python tools/make_descriptions.py"""
import os
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = 'https://github.com/CarlosNahuelcoy/Voice-of-the-Empire'; REL = REPO + '/releases/latest'
EN = dict(
 story='''I always play Stellaris as a space conqueror, and every conqueror needs a loyal adviser. You probably won't listen to them, but they'll be there anyway, through all your victories, your revenges and your war games.

So I made one. The mod adds a button to the bottom bar that opens a chat with your adviser. Write whatever you want and they answer in character, knowing how your empire is doing: planets, fleets, economy, technologies, wars and neighbours.''',
 whatt='What you can use them for', what=['Asking about your campaign or about how the game works.', 'Finding out which technologies you need before the one you want.', 'Checking whether you can beat a neighbour before you declare war (and then declaring it anyway).', 'Telling them your plans. They remember them, along with what you\'ve talked about, separately for each campaign.', 'Showing them your screen, if your AI model can see images.'],
 what2='From time to time they also speak up on their own, with a small notice on the button. You choose how often and about what, or turn it off.\n\nThey only know what you could know. If you have no intel on an empire, they\'ll tell you.',
 whot='Your adviser', who='There are more than 300 portraits to choose from. You can give them a name and write their personality yourself. Your ethics, civics, origin and government also change the way they talk.',
 inst='How to install',
 steam='Subscribing isn\'t enough: the chat needs a small program that Steam can\'t install.',
 steps=['Subscribe to the mod.', 'Download the zip that ends in "companion" from GitHub: @REL@', 'Close the game, extract the zip and double click "Install". It finds Stellaris and copies the files.', 'Turn the mod on in the launcher, start a campaign and press the adviser button in the bottom bar.'],
 nexus='Everything is in the zip: the mod, the program for the chat and an installer.',
 nsteps=['Download the zip with "Manual download". Don\'t use Vortex, because the files go in two different folders.', 'Close the game and extract the whole zip into any folder.', 'Double click "Install". It finds Stellaris and copies everything.', 'Turn the mod on in the launcher, start a campaign and press the adviser button in the bottom bar.'],
 nnote='To update, do the same with the new zip. If you already have the mod from the Workshop, the installer notices and doesn\'t copy it twice.\n\n',
 note='Windows may ask you to confirm "Install" because it comes from the internet. It\'s a text script, so you can open it with Notepad and read it first. The zip also has an "Uninstall" and the steps to do it by hand.',
 ait='The AI', ai='The adviser needs an AI service. Player2 is the default: you sign in and play. You can also use OpenRouter, OpenAI, Gemini or Groq with your own key, or a model on your PC with Ollama or LM Studio. Each service has its own prices and limits.',
 avt='If your antivirus complains', av='''The mod uses a DLL (version.dll) and a program (vote_overlay.exe), and they aren't signed because a certificate costs hundreds of dollars a year. Some antivirus programs distrust that.

version.dll is loaded by the game. It reads what the mod writes in the game's log, talks to the AI and runs the mod's scripts through the game's console. vote_overlay.exe draws the chat window. They don't touch your saves or the game's files.

The code is public, and there you'll find the SHA-256 of each file and the steps to build them yourself: @REPO@''',
 prt='What is sent to the AI', pr='Your messages, the recent conversation and a summary of your campaign go to the service you chose. Your screen is sent only if you press "My screen" or turn it on for every message. With Player2, the mod also tells it once a minute that it is still running. With a model on your PC, nothing leaves it. I don\'t collect anything.',
 cot='Good to know', co=['For Stellaris 4.6 on Windows. It works with campaigns you have already started.', 'It works with UI Overhaul Dynamic.', 'I haven\'t tested multiplayer or Ironman.', 'The window is in English and Spanish. The adviser answers in the language you write in, if your AI model speaks it.', 'The adviser gets things wrong sometimes.'],
 end='If something fails, leave a comment and tell me what the bridge.log file says. It\'s in Documents\\Paradox Interactive\\Stellaris\\voice_of_the_empire and has no keys in it.')
ES = dict(
 story='''Siempre juego Stellaris como un conquistador espacial, y todo conquistador necesita un fiel consejero. Probablemente no le hagas caso, pero ahí va a estar igual, acompañándote en todas tus victorias, tus venganzas y tus juegos de guerra.

Así que hice uno. El mod agrega un botón en la barra inferior que abre un chat con tu consejero. Escríbele lo que quieras y te responde como su personaje, sabiendo cómo va tu imperio: planetas, flotas, economía, tecnologías, guerras y vecinos.''',
 whatt='Para qué te sirve', what=['Preguntarle por tu partida o por cómo funciona el juego.', 'Saber qué tecnologías necesitas antes de la que quieres.', 'Ver si puedes ganarle a un vecino antes de declararle la guerra (y después declarársela igual).', 'Contarle tus planes. Los recuerda, junto con lo que han hablado, por separado en cada partida.', 'Mostrarle tu pantalla, si tu modelo de IA puede ver imágenes.'],
 what2='De vez en cuando también habla por su cuenta, con un pequeño aviso en el botón. Tú eliges cada cuánto y sobre qué, o lo apagas.\n\nSolo sabe lo que tú podrías saber. Si no tienes información de un imperio, te lo dice.',
 whot='Tu consejero', who='Hay más de 300 retratos para elegir. Puedes ponerle nombre y escribir tú su personalidad. Tus éticas, cívicos, origen y gobierno también cambian su forma de hablar.',
 inst='Cómo se instala',
 steam='Con suscribirte no basta: el chat necesita un pequeño programa que Steam no puede instalar.',
 steps=['Suscríbete al mod.', 'Descarga desde GitHub el zip que termina en «companion»: @REL@', 'Cierra el juego, extrae el zip y haz doble clic en «Install». Encuentra Stellaris y copia los archivos.', 'Activa el mod en el launcher, entra a una partida y presiona el botón del consejero en la barra inferior.'],
 nexus='Todo viene en el zip: el mod, el programa del chat y un instalador.',
 nsteps=['Descarga el zip con «Manual download». No uses Vortex, porque los archivos van en dos carpetas distintas.', 'Cierra el juego y extrae todo el zip en cualquier carpeta.', 'Haz doble clic en «Install». Encuentra Stellaris y copia todo.', 'Activa el mod en el launcher, entra a una partida y presiona el botón del consejero en la barra inferior.'],
 nnote='Para actualizar, haz lo mismo con el zip nuevo. Si ya tienes el mod por Workshop, el instalador se da cuenta y no lo copia dos veces.\n\n',
 note='Windows puede pedirte confirmación al abrir «Install», porque viene de Internet. Es un script de texto: puedes abrirlo con el Bloc de notas y leerlo antes. El zip también trae un «Uninstall» y los pasos para hacerlo a mano.',
 ait='La IA', ai='El consejero necesita un servicio de IA. Viene configurado con Player2: inicias sesión y juegas. También puedes usar OpenRouter, OpenAI, Gemini o Groq con tu propia clave, o un modelo en tu PC con Ollama o LM Studio. Cada servicio tiene sus precios y sus límites.',
 avt='Si tu antivirus se queja', av='''El mod usa una DLL (version.dll) y un programa (vote_overlay.exe), y no están firmados porque un certificado cuesta cientos de dólares al año. Algunos antivirus desconfían de eso.

version.dll la carga el juego. Lee lo que el mod escribe en el registro del juego, habla con la IA y ejecuta los scripts del mod mediante la consola del juego. vote_overlay.exe dibuja la ventana del chat. No tocan tus partidas guardadas ni los archivos del juego.

El código es público, y ahí están la huella SHA-256 de cada archivo y los pasos para compilarlos tú mismo: @REPO@''',
 prt='Qué se envía a la IA', pr='Tus mensajes, la conversación reciente y un resumen de tu partida van al servicio que elijas. Tu pantalla se envía solo si presionas «Mi pantalla» o si lo activas para todos los mensajes. Con Player2, el mod también le avisa una vez por minuto que sigue en marcha. Con un modelo en tu PC, no sale nada de ahí. Yo no recopilo nada.',
 cot='Conviene saber', co=['Para Stellaris 4.6 en Windows. Funciona con partidas ya empezadas.', 'Funciona con UI Overhaul Dynamic.', 'No he probado el multijugador ni el modo Ironman.', 'La ventana está en español e inglés. El consejero responde en el idioma en que le escribas, si tu modelo de IA lo habla.', 'El consejero a veces se equivoca.'],
 end='Si algo falla, deja un comentario y cuéntame qué dice el archivo bridge.log. Está en Documentos\\Paradox Interactive\\Stellaris\\voice_of_the_empire y no contiene claves.')

UL = lambda v: '[list]\n' + ''.join('[*]%s\n' % x for x in v) + '[/list]\n'
def page(d, H, OL, link, nexus):
    install = d['nexus'] + '\n' + OL(d['nsteps']) + d['nnote'] if nexus else d['steam'] + '\n' + OL(d['steps'])
    t = '\n\n'.join([d['story'], H(d['whatt']) + UL(d['what']) + d['what2'], H(d['whot']) + d['who'], H(d['inst']) + install + d['note'], H(d['ait']) + d['ai'],
                     H(d['avt']) + d['av'], H(d['prt']) + d['pr'], H(d['cot']) + UL(d['co']).rstrip('\n'), d['end']]) + '\n'
    return t.replace('@REL@', link(REL)).replace('@REPO@', link(REPO if d is EN else REPO + '/blob/main/README.es.md'))
steam = lambda d: page(d, lambda t: '[h1]%s[/h1]\n' % t, lambda v: '[olist]\n' + ''.join('[*]%s\n' % x for x in v) + '[/olist]\n', lambda u: u, False)
nexus = lambda d: page(d, lambda t: '[size=4][b]%s[/b][/size]\n' % t, lambda v: '[list=1]\n' + ''.join('[*]%s\n' % x for x in v) + '[/list]\n', lambda u: '[url=%s]%s[/url]' % (u, u), True)
def write(n, t):
    with open(os.path.join(R, n), 'w', encoding='utf-8', newline='\n') as f: f.write(t)
    print(n, len(t), 'characters', len(t.encode()), 'bytes')
write('publish/workshop_description_en.txt', steam(EN)); write('publish/workshop_description_es.txt', steam(ES))
write('publish/nexus_description.txt', nexus(EN) + '\n[line]\n\n[center][size=5][b]Español[/b][/size][/center]\n\n' + nexus(ES))
write('publish/nexus_summary.txt', 'I always play as a space conqueror, and every conqueror needs a loyal adviser, even one you\'ll probably ignore. Chat with yours: they know your empire, your wars and your neighbours, and they remember your plans.\n')
