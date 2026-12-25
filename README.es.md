# Voice of the Empire (Voz del Imperio)

![Voice of the Empire](publish/banner.png)

### [⬇ Descargar](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest)

También en [Steam Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=3862984641) y [Nexus Mods](https://www.nexusmods.com/stellaris/mods/227).

[Read in English](README.md)

Siempre juego Stellaris como un conquistador espacial, y todo conquistador necesita un fiel consejero. Probablemente no le hagas caso, pero ahí va a estar igual, acompañándote en todas tus victorias, tus venganzas y tus juegos de guerra.

Así que hice uno. El mod agrega un botón en la barra inferior que abre un chat con tu consejero. Escríbele lo que quieras y te responde como su personaje, sabiendo cómo va tu imperio: planetas, flotas, economía, tecnologías, guerras y vecinos.

| | |
|---|---|
| [![Hablando con el consejero](publish/screenshots/1-conversation.jpg)](publish/screenshots/1-conversation.jpg) | [![Pidiendo consejo](publish/screenshots/2-advice.jpg)](publish/screenshots/2-advice.jpg) |
| [![Eligiendo el retrato](publish/screenshots/3-choose-your-adviser.jpg)](publish/screenshots/3-choose-your-adviser.jpg) | [![Eligiendo la IA](publish/screenshots/4-settings.jpg)](publish/screenshots/4-settings.jpg) |

## Para qué te sirve

- Preguntarle por tu partida o por cómo funciona el juego.
- Saber qué tecnologías necesitas antes de la que quieres.
- Ver si puedes ganarle a un vecino antes de declararle la guerra (y después declarársela igual).
- Contarle tus planes. Los recuerda, junto con lo que han hablado, por separado en cada partida.
- Mostrarle tu pantalla, si tu modelo de IA puede ver imágenes.

De vez en cuando también habla por su cuenta, con un pequeño aviso en el botón. Tú eliges cada cuánto y sobre qué, o lo apagas.

Solo sabe lo que tú podrías saber. Si no tienes información de un imperio, te lo dice.

## Tu consejero

Hay más de 300 retratos para elegir. Puedes ponerle nombre y escribir tú su personalidad. Tus éticas, cívicos, origen y gobierno también cambian su forma de hablar.

## Cómo se instala

Todo viene en el zip: el mod, el programa del chat y un instalador.

1. Descarga el zip que termina en «full» desde la [última versión](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest). No uses Vortex, porque los archivos van en dos carpetas distintas.
2. Cierra el juego y extrae todo el zip en cualquier carpeta.
3. Haz doble clic en «Install». Encuentra Stellaris y copia todo.
4. Activa el mod en el launcher, entra a una partida y presiona el botón del consejero en la barra inferior.

Para actualizar, haz lo mismo con el zip nuevo. Si estás suscrito en [Workshop](https://steamcommunity.com/sharedfiles/filedetails/?id=3862984641), te basta con el zip «companion», más pequeño.

Windows puede pedirte confirmación al abrir «Install», porque viene de Internet. Es un script de texto: puedes abrirlo con el Bloc de notas y leerlo antes. El zip también trae un «Uninstall» y los pasos para hacerlo a mano.

## La IA

El consejero necesita un servicio de IA. Viene configurado con Player2: inicias sesión y juegas. También puedes usar OpenRouter, OpenAI, Gemini o Groq con tu propia clave, o un modelo en tu PC con Ollama o LM Studio. Cada servicio tiene sus precios y sus límites.

## Si tu antivirus se queja

El mod usa una DLL (version.dll) y un programa (vote_overlay.exe), y no están firmados porque un certificado cuesta cientos de dólares al año. Algunos antivirus desconfían de eso.

version.dll la carga el juego. Lee lo que el mod escribe en el registro del juego, habla con la IA y ejecuta los scripts del mod mediante la consola del juego. vote_overlay.exe dibuja la ventana del chat. No tocan tus partidas guardadas ni los archivos del juego.

Todo el código está aquí. Cada versión trae la huella SHA-256 de sus archivos, y también puedes hacerlos tú mismo: [Compilar el programa](#compilar-el-programa)

## Qué se envía a la IA

Tus mensajes, la conversación reciente y un resumen de tu partida van al servicio que elijas. Tu pantalla se envía solo si presionas «Mi pantalla» o si lo activas para todos los mensajes. F12 con el chat abierto, o su botón de cámara, guarda una foto del juego con el chat en Imágenes\Voice of the Empire, y se queda en tu PC. Con Player2, el mod también le avisa una vez por minuto que sigue en marcha. Con un modelo en tu PC, no sale nada de ahí. Yo no recopilo nada.

## Conviene saber

- Para Stellaris 4.6 en Windows. Funciona con partidas ya empezadas.
- Funciona con UI Overhaul Dynamic.
- No he probado el multijugador ni el modo Ironman.
- La ventana está en español e inglés. El consejero responde en el idioma en que le escribas, si tu modelo de IA lo habla.
- El consejero a veces se equivoca.

Si algo falla, abre un issue y adjunta el archivo bridge.log. Está en Documentos\Paradox Interactive\Stellaris\voice_of_the_empire y no contiene claves.

## Compilar el programa

Si no quieres usar mi DLL, haz la tuya. No hace falta saber programar:

1. Instala [Visual Studio 2022](https://visualstudio.microsoft.com/es/downloads/) (Community o Build Tools, los dos gratuitos) y marca «Desarrollo para el escritorio con C++».
2. En esta página, presiona Code > Download ZIP y extráelo.
3. Abre la carpeta `native` y haz doble clic en `build.bat`. En un minuto, más o menos, tendrás `version.dll` y `vote_overlay.exe` en `native/build`.
4. En la [última versión](https://github.com/CarlosNahuelcoy/Voice-of-the-Empire/releases/latest), descarga el zip «build-it-yourself». Trae todo menos esos dos archivos.
5. Extráelo, pon tus dos archivos en «1 - Stellaris game folder», cierra el juego y haz doble clic en «Install».

Tus archivos no tendrán la misma huella SHA-256 que los míos, porque cada compilación guarda su propia fecha y la versión del compilador.
