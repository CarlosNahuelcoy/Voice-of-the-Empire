# Voice of the Empire (Voz del Imperio)

![Voice of the Empire](publish/banner.png)

### [⬇ Descargar](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest)

[Read in English](README.md)

En Stellaris los imperios duran siglos. Los gobernantes mueren, las fronteras se mueven, y el amigo que firmó tu primer tratado puede ser quien venga por tu capital doscientos años después.

Todo gran líder necesita a alguien a su lado durante todo ese tiempo.

Voice of the Empire te da un consejero. Conoce tus mundos, tus flotas y a tus enemigos. Le hablas con tus propias palabras y te responde como el personaje que es.

¿Sueñas con conquistar? Medirá a tus vecinos, te dirá cuándo golpear y te avisará cuando sea un suicidio.
¿Prefieres los tratados a los acorazados? Te ayudará a elegir de quién hacerte amigo y qué ofrecerle.
¿Te pierdes con las cartas de tecnología? Te enseñará el camino hasta la que quieres, paso a paso.

Estará contigo en tu primera colonia y en tu peor derrota. Y si un día la galaxia entera se inclina ante ti, habrá sido testigo de cada paso.

| | |
|---|---|
| [![Hablando con el consejero](publish/screenshots/1-conversation.jpg)](publish/screenshots/1-conversation.jpg) | [![Pidiendo consejo](publish/screenshots/2-advice.jpg)](publish/screenshots/2-advice.jpg) |
| [![Eligiendo el retrato](publish/screenshots/3-choose-your-adviser.jpg)](publish/screenshots/3-choose-your-adviser.jpg) | [![Eligiendo la IA](publish/screenshots/4-settings.jpg)](publish/screenshots/4-settings.jpg) |

## Cosas que puedes preguntarle

- «¿Cómo vamos?»
- «Quiero acorazados. ¿Qué tengo que investigar antes?»
- «Perdimos Thegglan III. ¿Podemos recuperarla?»
- «Soy nuevo. ¿Para qué sirve la unidad?»
- «A partir de ahora somos un imperio pacífico y comerciante. Recuérdalo.»

## ¿Quién será?

Tú eliges. Hay más de 300 retratos: un reptiliano que tiene todo el tiempo del mundo, un viejo litoide de pocas palabras, una máquina que piensa en márgenes de error. Ponle nombre, o escribe tú su personalidad. Un pirata gruñón que te llame capitán funciona muy bien.

También lo moldean tus éticas, tu origen, tus cívicos y tu gobierno. El consejero de un militarista fanático no habla como el de un pacifista.

Recuerda tus metas y lo que han hablado, por separado en cada partida. De vez en cuando vendrá él a buscarte, con un pequeño aviso en su botón. Tú decides cada cuánto y sobre qué temas, o lo apagas.

Solo sabe lo que tú podrías saber. Si no tienes información de un imperio, te lo dirá.

## Cómo se instala

1. Descarga el zip «full» (descarga manual: Vortex no admite Stellaris de forma oficial).
2. Cierra el juego, extrae el zip y haz doble clic en «Install». Encuentra Stellaris y lo copia todo por ti.
3. Activa el mod en el launcher y presiona el botón del consejero en la barra inferior.
¿Ya estás suscrito en Workshop? Entonces te basta con el zip «companion», más pequeño.

Windows puede pedirte confirmación al abrir «Install», porque viene de Internet. Es un script de texto, así que puedes leerlo antes. El zip trae también un «Uninstall» y los pasos para hacerlo a mano.

## La IA

Player2 viene configurado: inicias sesión y juegas, sin claves. También puedes usar OpenRouter, OpenAI, Gemini o Groq con tu propia clave, o un modelo en tu PC con Ollama o LM Studio. Cada proveedor tiene sus precios y sus límites.

## ¿Protestarán Windows o mi antivirus?

Puede que sí. Windows desconfía de cualquier DLL que venga de Internet, así que te cuento qué hace cada archivo. El juego carga version.dll al arrancar. Ese archivo lee las líneas que el mod escribe en el registro del juego, habla con la IA que elegiste y ejecuta los scripts del propio mod mediante el comando de consola del juego. vote_overlay.exe dibuja la ventana del consejero. No tocan tus partidas guardadas ni los archivos del juego.

Ninguno de los dos está firmado, porque un certificado cuesta cientos de dólares al año, y algunos antivirus desconfían de cualquier DLL sin firmar que esté junto a un juego.

Por eso todo el código es público: cualquiera puede leerlo y ver lo que hace. Cada versión publica la huella SHA-256 de sus archivos, para que compruebes que tu copia es la original. Y si prefieres no descargar la DLL, puedes compilarla por tu cuenta con el código, paso a paso aquí: [Compilar el programa](#compilar-el-programa)

## Qué sale de tu computadora

Tus mensajes, la conversación reciente y un resumen de la partida van al proveedor de IA que elijas. La imagen del juego se envía solo si presionas «Mi pantalla» o lo activas para todos los mensajes. F12 con el chat abierto, o su botón de cámara, guarda una foto del juego con el chat en Imágenes\Voice of the Empire, y se queda en tu PC. Mientras usas Player2, el mod también le indica una vez por minuto que sigue en marcha. Con un modelo en tu PC, todo se queda ahí. Yo no recojo nada.

## Antes de que preguntes

- Hecho para Stellaris 4.6 en Windows. Puedes agregarlo a una partida ya empezada.
- Se lleva bien con los mods que cambian la barra inferior, como UI Overhaul Dynamic.
- No he probado el multijugador ni el modo Hombre de hierro.
- La ventana está en español e inglés. Tu consejero responde en el idioma en que le escribas, si tu modelo de IA lo habla.
- Es una IA. A veces se equivocará, como cualquier consejero.
- Hice este mod con ayuda de IA.

Si algo falla, cuéntamelo y adjunta el archivo bridge.log de Documentos\Paradox Interactive\Stellaris\voice_of_the_empire. No contiene claves.

Mod no oficial. Stellaris y sus imágenes pertenecen a Paradox Interactive.

## Compilar el programa

Si no quieres usar mi DLL, haz la tuya. No hace falta saber programar:

1. Instala [Visual Studio 2022](https://visualstudio.microsoft.com/es/downloads/) (Community o Build Tools, los dos gratuitos) y marca «Desarrollo para el escritorio con C++».
2. En esta página, presiona Code > Download ZIP y extráelo.
3. Abre la carpeta `native` y haz doble clic en `build.bat`. En un minuto, más o menos, tendrás `version.dll` y `vote_overlay.exe` en `native/build`.
4. En la [última versión](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest), descarga el zip «build-it-yourself». Trae todo menos esos dos archivos.
5. Extráelo, pon tus dos archivos en «1 - Stellaris game folder», cierra el juego y haz doble clic en «Install».

Tus archivos no tendrán la misma huella SHA-256 que los míos, porque cada compilación guarda su propia fecha y la versión del compilador.
