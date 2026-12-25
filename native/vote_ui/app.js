// Voice of the Empire - adviser window (runs inside vote_overlay.exe, WebView2).
// Messages from the game (version.dll) arrive as JSON objects; messages to it are one text line:
// a command and its fields separated by tabs, each field URI-encoded.
'use strict';
window.addEventListener('error', (e) => { try { window.chrome.webview.postMessage('log\t' + encodeURIComponent(e.message + ' @' + e.lineno)); } catch {} });
const host = window.chrome && window.chrome.webview;
const $ = (s) => document.querySelector(s);
const $$ = (s) => [...document.querySelectorAll(s)];

// ---------------------------------------------------------------- texts (English base, Spanish on top)
const ES = {
  'Voice of the Empire': 'Voz del Imperio', 'Conversation': 'Conversación', 'Adviser': 'Consejero', 'Settings': 'Ajustes',
  'No portrait chosen yet': 'Aún no has elegido retrato', 'Imperial adviser': 'Consejero imperial',
  'Clear…': 'Borrar…', 'Send': 'Enviar',
  'Write to your adviser… (Enter sends, Shift+Enter new line)': 'Escribe a tu consejero… (Enter envía, Mayús+Enter nueva línea)',
  'Gender': 'Género', 'Male': 'Masculino', 'Female': 'Femenino', 'Other': 'Otro', 'Species': 'Especie',
  "Ruler's species": 'Especie del gobernante', 'Another species': 'Otra especie',
  '↶ Undo appearance changes': '↶ Deshacer cambios de aspecto',
  'Appearance changes apply at once.': 'Los cambios de aspecto se aplican de inmediato.',
  'What your adviser says it is. Empty = according to the portrait.': 'Lo que tu consejero dice ser. Vacío = según el retrato.',
  'Save a photo of the game with this window (F12)': 'Guardar una foto del juego con esta ventana (F12)',
  'Photo saved in Pictures › Voice of the Empire': 'Foto guardada en Imágenes › Voice of the Empire', 'Open folder': 'Abrir carpeta',
  'The photo could not be saved.': 'No se pudo guardar la foto.',
  'My screen': 'Mi pantalla', 'Remove': 'Quitar', 'Taking the picture…': 'Capturando…',
  'Show your adviser what is on the game screen now (needs an AI model with vision)': 'Muéstrale a tu consejero lo que hay ahora en la pantalla del juego (necesita un modelo de IA con visión)',
  'Your adviser will see this picture of the game with your next message.': 'Tu consejero verá esta imagen del juego con tu próximo mensaje.',
  'The picture of the game could not be taken.': 'No se pudo capturar la imagen del juego.',
  'What do you see on my screen, and what do you advise?': '¿Qué ves en mi pantalla y qué me aconsejas?',
  'What should I do now?': '¿Qué debería hacer ahora?', 'What is our biggest problem?': '¿Cuál es nuestro mayor problema?',
  'Who should worry us?': '¿Quién debería preocuparnos?', 'How can we grow?': '¿Cómo podemos crecer?',
  'Portrait': 'Retrato', 'Name and personality': 'Nombre y personalidad', 'Name': 'Nombre', 'Personality': 'Personalidad',
  'Personality instructions': 'Instrucciones de personalidad',
  'Free text: how it talks, what it cares about, its story, what it should never do…': 'Texto libre: cómo habla, qué le importa, su historia, qué no debe hacer nunca…',
  'Save': 'Guardar', 'AI provider': 'Proveedor de IA', 'Model (empty = default)': 'Modelo (vacío = predeterminado)',
  'API key (empty = keep the saved one)': 'Clave API (vacío = conservar la guardada)', 'Show': 'Ver', 'Hide': 'Ocultar',
  'Server URL': 'URL del servidor', 'Comments on its own': 'Habla por su cuenta', 'On': 'Sí', 'Off': 'No',
  
  'Your adviser sees the game screen': 'Tu consejero ve la pantalla del juego',
  'Only when I press “My screen”': 'Solo cuando presione «Mi pantalla»', 'Always, with each message': 'Siempre, con cada mensaje',
  'It sees the screen only with the message for which you press the button in the chat.': 'Solo ve la pantalla en el mensaje para el que presiones el botón del chat.',
  'Each message you send takes a picture of the game and sends it to the AI provider. Answers may take longer and use up more of your quota. It needs an AI model with vision.': 'Con cada mensaje que envíes se captura el juego y la imagen va al proveedor de IA. Las respuestas pueden tardar más y gastar más cuota. Necesita un modelo de IA con visión.',
  'Your adviser sees the game screen with each message (you can change it in Settings)': 'Tu consejero ve la pantalla del juego con cada mensaje (puedes cambiarlo en Ajustes)',
  'The picture of the game could not be taken, so this message goes without it.': 'No se pudo capturar la imagen del juego, así que este mensaje va sin ella.',
  'Artificial intelligence': 'Inteligencia artificial', 'Speaks without being asked': 'Habla sin que le preguntes', 'Subjects': 'Temas',
  'War and threats': 'Guerra y amenazas', 'Economy': 'Economía', 'Diplomacy': 'Diplomacia', 'Science and expansion': 'Ciencia y expansión',
  'Planets and leaders': 'Planetas y líderes', 'Small talk': 'Misceláneo',
  'Minimum rest between comments (minutes)': 'Descanso mínimo entre comentarios (minutos)',
  'Chance of speaking each game month': 'Probabilidad de hablar cada mes de juego',
  'Always: it speaks as soon as the rest is over, at regular intervals.': 'Siempre: habla en cuanto termina el descanso, a intervalos regulares.',
  'Once the rest is over, it rolls the dice each game month. On average, it takes {n} more months to speak.': 'Cuando termina el descanso, tira los dados cada mes de juego. En promedio, tarda {n} meses más en hablar.',
  'Serious news on these subjects (a new war, an occupied planet, resources running out) is told at once, without dice.': 'Las noticias graves de estos temas (una guerra nueva, un planeta ocupado, recursos que se agotan) te las cuenta de inmediato, sin dados.',
  'Choose at least one subject, or it will say nothing on its own.': 'Elige al menos un tema, o no dirá nada por su cuenta.',
  'Save and test': 'Guardar y probar',
  'Saving…': 'Guardando…', 'Testing the connection…': 'Probando la conexión…', 'You': 'Tú',
  'What do you want to clear?': '¿Qué quieres borrar?', 'Only the conversation': 'Solo la conversación',
  'Sound of the notice when it has something to tell you': 'Sonido del aviso cuando tiene algo que decirte', 'Cancel': 'Cancelar', 'The conversation and the memory': 'La conversación y la memoria',
  'Your adviser still remembers your goals and what you have been through.': 'Tu consejero seguirá recordando tus objetivos y lo que han vivido juntos.',
  'Your adviser forgets everything about this campaign and starts from scratch. This cannot be undone.': 'Tu consejero olvida todo lo de esta partida y empieza de cero. No se puede deshacer.',
  'Memory': 'Memoria', 'Your goals and your role': 'Tus objetivos y tu papel', 'What it remembers': 'Lo que recuerda',
  'Your adviser writes this by itself while you talk, and it guides its advice. Each campaign has its own. You can correct it.': 'Tu consejero lo escribe solo mientras conversan, y guía sus consejos. Cada partida tiene la suya. Puedes corregirla.',
  'Example: be a great conquering military empire; never make peace with the Yldarana.': 'Ejemplo: ser un gran imperio militar conquistador; no hacer nunca la paz con los Yldarana.',
  'Decisions, plans, advice given and what came of it.': 'Decisiones, planes, consejos dados y en qué quedaron.',
  'Picture not available': 'Imagen no disponible',
  'Automatic': 'Automática', 'Loyal': 'Leal', 'Sarcastic': 'Sarcástica', 'Logical': 'Lógica', 'Mystical': 'Mística',
  'Bellicose': 'Belicosa', 'Diplomatic': 'Diplomática',
  'Humanoid': 'Humanoide', 'Mammalian': 'Mamífero', 'Reptilian': 'Reptiloide', 'Avian': 'Aviarioide', 'Arthropoid': 'Artropoide',
  'Molluscoid': 'Moluscoide', 'Fungoid': 'Fungoide', 'Plantoid': 'Plantoide', 'Lithoid': 'Litoideo', 'Necroid': 'Necroide',
  'Aquatic': 'Acuático', 'Toxoid': 'Toxoide', 'Machine': 'Máquina', 'Cybernetic': 'Cibernético', 'Synthetic': 'Sintético',
  'Psionic': 'Psiónico', 'Thermophile': 'Termófilo',
  'Free AI. With the Player2 app open it connects by itself; otherwise your browser opens once to sign in.': 'IA gratuita. Con la app de Player2 abierta se conecta sola; si no, se abre el navegador una vez para iniciar sesión.',
  'Many models, some free. Key at openrouter.ai/keys': 'Muchos modelos, algunos gratis. Clave en openrouter.ai/keys',
  'Paid. Key at platform.openai.com/api-keys': 'De pago. Clave en platform.openai.com/api-keys',
  'Google, with a free tier. Key at aistudio.google.com/apikey': 'Google, con nivel gratuito. Clave en aistudio.google.com/apikey',
  'Fast, with a free tier. Key at console.groq.com/keys': 'Rápido, con nivel gratuito. Clave en console.groq.com/keys',
  'Runs on your PC, no key. Install Ollama and download a model (ollama pull llama3.2).': 'En tu PC, sin clave. Instala Ollama y descarga un modelo (ollama pull llama3.2).',
  'Any OpenAI-compatible server (LM Studio, KoboldCpp…). Type its URL.': 'Cualquier servidor compatible con OpenAI (LM Studio, KoboldCpp…). Escribe su URL.',
  'No AI: repeats what you write. To test the mod.': 'Sin IA: repite lo que escribes. Para probar el mod.',
  'Free': 'Gratis', 'API key': 'Clave API', 'Local': 'Local', 'Your server': 'Tu servidor', 'Test': 'Prueba', 'Custom': 'Otro', 'Echo': 'Eco',
};
let lang = 'en';
const T = (s) => (lang === 'es' && ES[s]) || s;
function translate() {
  $$('[data-t]').forEach((e) => { e.textContent = T(e.dataset.t); });
  $$('[data-tip]').forEach((e) => { e.title = T(e.dataset.tip); });
  $$('[data-ph]').forEach((e) => { e.placeholder = T(e.dataset.ph); });
}

// ---------------------------------------------------------------- talking to the game
function send(...fields) {
  const line = fields.map((f) => encodeURIComponent(String(f))).join('\t');
  if (host) host.postMessage(line); else console.log('→', fields);
}
function hideWindow() { if (host) host.postMessage('hide'); }

// ---------------------------------------------------------------- state
const S = { page: 0, you: 'You', name: '', info: '', persona: 0, gender: '', portrait: '', species: '',
  cats: [], index: {}, cat: '', provider: 'player2', proactive: '1', sound: '1', idle: '15', chance: 10, off: [], vision: 'ask', visionPick: 'ask' };
const CATS = { HUM: 'Humanoid', MAM: 'Mammalian', REP: 'Reptilian', AVI: 'Avian', ART: 'Arthropoid', MOL: 'Molluscoid', FUN: 'Fungoid',
  PLANT: 'Plantoid', LITHOID: 'Lithoid', NECROID: 'Necroid', AQUATIC: 'Aquatic', TOX: 'Toxoid', MACHINE: 'Machine',
  CYBERNETIC: 'Cybernetic', SYNTH: 'Synthetic', PSIONIC: 'Psionic', INF: 'Thermophile', BIOGENESIS_CAT: 'BioGenesis' };
const PERSONAS = ['Automatic', 'Loyal', 'Sarcastic', 'Logical', 'Mystical', 'Bellicose', 'Diplomatic'];
const PROVIDERS = [
  ['player2', 'Player2', 'Free', 'Free AI. With the Player2 app open it connects by itself; otherwise your browser opens once to sign in.'],
  ['openrouter', 'OpenRouter', 'API key', 'Many models, some free. Key at openrouter.ai/keys'],
  ['openai', 'OpenAI', 'API key', 'Paid. Key at platform.openai.com/api-keys'],
  ['gemini', 'Gemini', 'API key', 'Google, with a free tier. Key at aistudio.google.com/apikey'],
  ['groq', 'Groq', 'API key', 'Fast, with a free tier. Key at console.groq.com/keys'],
  ['ollama', 'Ollama', 'Local', 'Runs on your PC, no key. Install Ollama and download a model (ollama pull llama3.2).'],
  ['custom', 'Custom', 'Your server', 'Any OpenAI-compatible server (LM Studio, KoboldCpp…). Type its URL.'],
  ['eco', 'Echo', 'Test', 'No AI: repeats what you write. To test the mod.'],
];

// ---------------------------------------------------------------- pages
function showPage(p) {
  S.page = p;
  $$('.page').forEach((e, i) => e.classList.toggle('on', i === p));
  $$('#tabs button').forEach((b) => b.classList.toggle('on', +b.dataset.page === p));
  if (p === 0) setTimeout(() => $('#input').focus(), 30);
  if (p === 1) markTile();
}
$$('#tabs button').forEach((b) => b.addEventListener('click', () => showPage(+b.dataset.page)));
$('#close').addEventListener('click', hideWindow);
document.addEventListener('keydown', (e) => { if (e.key === 'Escape') { e.preventDefault(); if ($('#askClear').hidden) hideWindow(); else askClear(false); } });
$('#head').addEventListener('mousedown', (e) => {
  if (e.button === 0 && !e.target.closest('button') && host) host.postMessage('drag');
});
$$('#p1 .subtabs button').forEach((b) => b.addEventListener('click', () => {
  $$('#p1 .subtabs button').forEach((x) => x.classList.toggle('on', x === b));
  $$('.sub').forEach((s) => { s.hidden = s.id !== 'sub-' + b.dataset.sub; });
}));

// ---------------------------------------------------------------- conversation
const log = $('#log');
function entry(kind, text) {
  const d = document.createElement('div');
  if (kind === 2) {
    d.className = 'note';
    let t = text;
    if (/(\.\.\.|…)$/.test(t)) { d.classList.add('thinking'); t = t.replace(/(\.\.\.|…)$/, ''); }
    if (/^(error|fall|no |the |la |el )/i.test(t) && /(error|fail|fall|no se|could not|not |sin )/i.test(t)) d.classList.add('err');
    d.textContent = t;
  } else {
    d.className = 'msg ' + (kind === 0 ? 'you' : 'adv');
    const who = document.createElement('span'); who.className = 'who';
    who.textContent = kind === 0 ? S.you : (S.name || T('Adviser'));
    d.append(who, document.createTextNode(text));
  }
  return d;
}
function addEntry(kind, text) { log.append(entry(kind, text)); log.scrollTop = log.scrollHeight; }
function replaceLast(kind, text) { if (log.lastElementChild) log.lastElementChild.remove(); addEntry(kind, text); }
const input = $('#input');
function grow() { input.style.height = 'auto'; input.style.height = Math.min(120, input.scrollHeight + 2) + 'px'; }
input.addEventListener('input', grow);
input.addEventListener('keydown', (e) => {
  if (e.key === 'Enter' && !e.shiftKey && !e.isComposing) { e.preventDefault(); sendChat(); }
});
let shot = false;   // a picture of the game is waiting to go with the next message
function setShot(img) { shot = !!img; $('#shotBox').hidden = !shot; if (shot) $('#shotImg').src = img; else $('#shotImg').removeAttribute('src'); }
function sendChat(text) {
  const t = (text || input.value).trim() || (shot ? T('What do you see on my screen, and what do you advise?') : '');
  if (!t || waiting) return;
  if (!text) { input.value = ''; grow(); }
  if (S.vision === 'always' && !shot) {   // the picture first; the message leaves when it arrives
    waiting = { text: t, timer: setTimeout(() => sendWaiting(false), 4000) };
    if (host) host.postMessage('shot'); else onMessage({ t: 'shot', img: 'portraits/human.webp' });
    return;
  }
  send('send', t, shot ? 1 : 0);
  setShot('');
}
let waiting = null;
function sendWaiting(ok) {
  const w = waiting; waiting = null; clearTimeout(w.timer);
  send('send', w.text, ok ? 2 : 0);
  if (!ok) addEntry(2, T('The picture of the game could not be taken, so this message goes without it.'));
}
$('#shot').addEventListener('click', () => { $('#shot').disabled = true; if (host) host.postMessage('shot'); else onMessage({ t: 'shot', img: 'portraits/human.webp' }); input.focus(); });
// F12: the window program takes the photo, with this window in it; the notice goes away before and appears after.
let photoTimer = 0;
function photoNotice(s) {
  clearTimeout(photoTimer);
  const b = $('#photo'); b.hidden = s === 'start';
  if (s === 'start') return;
  $('#photoText').textContent = T(s === 'ok' ? 'Photo saved in Pictures › Voice of the Empire' : 'The photo could not be saved.');
  $('#photoOpen').hidden = s !== 'ok';
  photoTimer = setTimeout(() => { b.hidden = true; }, 4000);
}
const takePhoto = () => { if (host) host.postMessage('photo'); };
$('#camera').addEventListener('click', takePhoto);
document.addEventListener('keydown', (e) => { if (e.key === 'F12' && !e.repeat) { e.preventDefault(); takePhoto(); } });
$('#photoOpen').addEventListener('click', () => { $('#photo').hidden = true; if (host) host.postMessage('photos'); });
$('#shotDrop').addEventListener('click', () => { setShot(''); if (host) host.postMessage('noshot'); input.focus(); });
['What should I do now?', 'What is our biggest problem?', 'Who should worry us?', 'How can we grow?'].forEach((q) => {
  const b = document.createElement('button'); b.dataset.t = q;
  b.addEventListener('click', () => { sendChat(T(q)); input.focus(); });
  $('#quick').append(b);
});
$('#send').addEventListener('click', () => { sendChat(); input.focus(); });
function askClear(open) { $('#askClear').hidden = !open; if (open) $('#clearNo').focus(); else input.focus(); }
function clearTalk(all) {
  askClear(false); log.innerHTML = '';
  if (all) { memEdited = false; $('#memGoals').value = $('#memNotes').value = ''; }
  send('clear', all ? 1 : 0);
}
$('#clear').addEventListener('click', () => askClear(true));
$('#clearNo').addEventListener('click', () => askClear(false));
$('#clearTalk').addEventListener('click', () => clearTalk(false));
$('#clearAll').addEventListener('click', () => clearTalk(true));
$('#askClear').addEventListener('click', (e) => { if (e.target === $('#askClear')) askClear(false); });

// ---------------------------------------------------------------- adviser: look
function imgFor(key, gender) {
  const e = S.index[key];
  if (!e) return '';
  const f = (gender === 'female' && e.f) || e.m || e.f;
  return f ? 'portraits/' + f + '?v=3' : '';   // v: so that an update is not hidden by the saved copy
}
function setPortrait(box, key) {
  const src = imgFor(key, S.gender);
  const img = box.querySelector('img');
  box.classList.toggle('has', !!src);
  if (src) img.src = src; else img.removeAttribute('src');
}
function refreshLook() {
  setPortrait($('#chatPortrait').parentElement, S.portrait);
  setPortrait($('#lookPortrait').parentElement, S.portrait);
  $$('#genders button').forEach((b) => b.classList.toggle('on', b.dataset.g === S.gender));
  markTile();
}
function buildCats() {
  const box = $('#cats'); box.innerHTML = '';
  // Portraits without a picture (unused or from a missing DLC) are not offered.
  if (Object.keys(S.index).length) S.cats = S.cats.map((c) => ({ name: c.name, keys: c.keys.filter((k) => S.index[k]) })).filter((c) => c.keys.length);
  S.cats.forEach((c) => {
    const b = document.createElement('button');
    b.textContent = T(CATS[c.name] || c.name.replace(/_CAT$/, '').toLowerCase());
    b.dataset.cat = c.name;
    b.addEventListener('click', () => { S.cat = c.name; buildGrid(); });
    box.append(b);
  });
  if (!S.cat) {
    const mine = S.cats.find((c) => c.keys.includes(S.portrait));
    S.cat = mine ? mine.name : (S.cats[0] && S.cats[0].name) || '';
  }
  buildGrid();
}
function buildGrid() {
  $$('#cats button').forEach((b) => b.classList.toggle('on', b.dataset.cat === S.cat));
  const cat = S.cats.find((c) => c.name === S.cat);
  const grid = $('#grid'); grid.innerHTML = '';
  if (!cat) return;
  cat.keys.forEach((k) => {
    const t = document.createElement('div');
    t.className = 'tile'; t.dataset.key = k;
    const src = imgFor(k, S.gender);
    if (src) { const im = document.createElement('img'); im.loading = 'lazy'; im.src = src; t.append(im); }
    else { t.classList.add('missing'); t.textContent = T('Picture not available'); }
    t.title = k;
    t.addEventListener('click', () => { S.portrait = k; refreshLook(); send('look', k); });
    grid.append(t);
  });
  markTile();
}
function markTile() { $$('.tile').forEach((t) => t.classList.toggle('on', t.dataset.key === S.portrait)); }
$$('#genders button').forEach((b) => b.addEventListener('click', () => {
  S.gender = b.dataset.g; refreshLook(); buildGrid(); send('gender', S.gender);
}));
$('#species').addEventListener('change', () => send('speciesName', $('#species').value.trim()));
$('#species').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('#species').blur(); });
$('#spRuler').addEventListener('click', () => send('species', 'ruler'));
$('#spOther').addEventListener('click', () => send('species', 'other'));
$('#undo').addEventListener('click', () => send('undo'));

// ---------------------------------------------------------------- adviser: name and personality
const personas = $('#personas');
PERSONAS.forEach((p, i) => {
  const b = document.createElement('button'); b.dataset.t = p; b.dataset.v = i;
  b.addEventListener('click', () => { S.persona = i; markPersona(); });
  personas.append(b);
});
function markPersona() { $$('#personas button').forEach((b) => b.classList.toggle('on', +b.dataset.v === S.persona)); }
$('#saveAdviser').addEventListener('click', () => {
  $('#advStatus').textContent = T('Saving…');
  send('saveAdviser', $('#name').value.trim(), S.persona, $('#prompt').value);
});

// ---------------------------------------------------------------- adviser: memory
let memEdited = false;   // what the player is writing is not overwritten by an update
['#memGoals', '#memNotes'].forEach((s) => $(s).addEventListener('input', () => { memEdited = true; $('#memStatus').textContent = ''; }));
$('#saveMemory').addEventListener('click', () => {
  $('#memStatus').textContent = T('Saving…');
  send('saveMemory', $('#memGoals').value, $('#memNotes').value);
});

// ---------------------------------------------------------------- settings
const provBox = $('#providers');
PROVIDERS.forEach(([id, name, kind]) => {
  const b = document.createElement('button'); b.className = 'prov'; b.dataset.p = id;
  b.innerHTML = '<b></b><small></small>';
  b.querySelector('b').dataset.t = name; b.querySelector('small').dataset.t = kind;
  b.addEventListener('click', () => { S.provider = id; markProvider(); });
  provBox.append(b);
});
function markProvider() {
  $$('.prov').forEach((b) => b.classList.toggle('on', b.dataset.p === S.provider));
  const p = PROVIDERS.find((x) => x[0] === S.provider);
  $('#provHint').textContent = p ? T(p[3]) : '';
  const needsKey = ['openrouter', 'openai', 'gemini', 'groq', 'custom'].includes(S.provider);
  $('#keyField').style.visibility = needsKey ? 'visible' : 'hidden';
  $('#urlField').style.visibility = ['custom', 'ollama'].includes(S.provider) ? 'visible' : 'hidden';
}
function seg(id, key) {
  $$('#' + id + ' button').forEach((b) => b.addEventListener('click', () => { S[key] = b.dataset.v; markSeg(id, key); }));
}
function markSeg(id, key) { $$('#' + id + ' button').forEach((b) => b.classList.toggle('on', b.dataset.v === String(S[key]))); }
seg('proactive', 'proactive'); seg('sound', 'sound'); seg('idle', 'idle');
$$('#proactive button').forEach((b) => b.addEventListener('click', markTalk));
$$('#subjects button').forEach((b) => b.addEventListener('click', () => {
  const s = b.dataset.s; S.off = S.off.includes(s) ? S.off.filter((x) => x !== s) : [...S.off, s]; markTalk();
}));
$('#chance').addEventListener('input', () => { S.chance = +$('#chance').value; markTalk(); });
function markTalk() {
  markSeg('proactive', 'proactive'); markSeg('sound', 'sound'); markSeg('idle', 'idle');
  $('#talkMore').classList.toggle('dim', S.proactive !== '1');
  const all = $$('#subjects button'); all.forEach((b) => b.classList.toggle('on', !S.off.includes(b.dataset.s)));
  const none = all.every((b) => S.off.includes(b.dataset.s));
  $('#subjectHint').textContent = T(none ? 'Choose at least one subject, or it will say nothing on its own.' : 'Serious news on these subjects (a new war, an occupied planet, resources running out) is told at once, without dice.');
  $('#subjectHint').classList.toggle('bad', none);
  $('#chance').value = S.chance; $('#chance').style.setProperty('--p', (S.chance - 5) / 95 * 100 + '%'); $('#chanceVal').textContent = S.chance + ' %';
  $('#chanceHint').textContent = S.chance >= 100 ? T('Always: it speaks as soon as the rest is over, at regular intervals.')
    : T('Once the rest is over, it rolls the dice each game month. On average, it takes {n} more months to speak.').replace('{n}', Math.round(100 / S.chance));
}
$$('#cfgTabs button').forEach((b) => b.addEventListener('click', () => {
  $$('#cfgTabs button').forEach((x) => x.classList.toggle('on', x === b));
  ['ai', 'talk'].forEach((n) => { $('#cfg-' + n).hidden = n !== b.dataset.cfg; });
  $('#testCfg').hidden = b.dataset.cfg !== 'ai';
}));
$('#showKey').addEventListener('click', () => {
  const k = $('#key'); k.type = k.type === 'password' ? 'text' : 'password';
  $('#showKey').textContent = T(k.type === 'password' ? 'Show' : 'Hide');
});
seg('vision', 'visionPick'); $$('#vision button').forEach((b) => b.addEventListener('click', markVision));
function markVision() {   // S.visionPick: chosen on this page; S.vision: saved, the one the chat follows
  markSeg('vision', 'visionPick');
  $('#visionHint').textContent = T(S.visionPick === 'always'
    ? 'Each message you send takes a picture of the game and sends it to the AI provider. Answers may take longer and use up more of your quota. It needs an AI model with vision.'
    : 'It sees the screen only with the message for which you press the button in the chat.');
  const b = $('#shot'), on = S.vision === 'always'; b.classList.toggle('on', on);
  b.title = T(on ? 'Your adviser sees the game screen with each message (you can change it in Settings)' : b.dataset.tip);
}
function saveSettings(test) {
  const st = $('#cfgStatus'); st.classList.remove('bad');
  st.textContent = T(test ? 'Testing the connection…' : 'Saving…');
  send('saveSettings', S.provider, $('#model').value, $('#key').value, $('#url').value, S.proactive, S.idle, test ? 1 : 0, S.chance, S.off.join(','), S.visionPick, S.sound);
  $('#key').value = '';
}
$('#saveCfg').addEventListener('click', () => saveSettings(false));
$('#testCfg').addEventListener('click', () => saveSettings(true));

// ---------------------------------------------------------------- messages from the game
function onMessage(m) {
  switch (m.t) {
    case 'init':
      lang = /span/i.test(m.lang || '') ? 'es' : 'en';
      S.you = m.you || T('You');
      translate(); buildCats(); markProvider(); markTalk(); markVision(); break;
    case 'show': showPage(typeof m.page === 'number' ? m.page : S.page); break;
    case 'hide': break;
    case 'chat': log.innerHTML = ''; (m.items || []).forEach(([k, t]) => addEntry(k, t)); break;
    case 'add': addEntry(m.k, m.text); break;
    case 'replace': replaceLast(m.k, m.text); break;
    case 'adviser':
      S.name = m.name || ''; S.info = m.info || '';
      $('#advName').textContent = S.name || '—'; $('#chatName').textContent = S.name || '—';
      $('#chatInfo').textContent = S.info.replace(/^[^\n]*\n/, '');
      if (m.refill) {
        $('#name').value = S.name; $('#prompt').value = m.prompt || '';
        S.persona = m.persona || 0; markPersona(); $('#advStatus').textContent = '';
      }
      break;
    case 'settings':
      S.provider = m.provider || 'player2'; S.proactive = m.proactive ? '1' : '0'; S.idle = String(m.idle || 15); S.sound = m.sound === false ? '0' : '1';
      S.chance = m.chance || 10; S.off = (m.off || '').split(',').filter(Boolean);
      S.vision = S.visionPick = m.vision === 'always' ? 'always' : 'ask';
      $('#model').value = m.model || ''; $('#url').value = m.url || ''; $('#key').value = '';
      $('#cfgStatus').textContent = m.summary || '';
      markProvider(); markTalk(); markVision();
      break;
    case 'status': {
      const el = m.page === 2 ? $('#cfgStatus') : m.page === 3 ? $('#memStatus') : $('#advStatus');
      el.textContent = m.text || '';
      el.classList.toggle('bad', /fail|falló|error/i.test(m.text || ''));
      break;
    }
    case 'memory':
      if (memEdited && !m.refill) break;
      $('#memGoals').value = m.goals || ''; $('#memNotes').value = m.notes || '';
      memEdited = false; $('#memStatus').textContent = '';
      break;
    case 'shot':
      if (waiting) { sendWaiting(!!m.img); break; }
      $('#shot').disabled = false; setShot(m.img || '');
      if (!m.img) addEntry(2, T('The picture of the game could not be taken.'));
      break;
    case 'photo': photoNotice(m.s); break;
    case 'gallery': S.cats = m.cats || []; buildCats(); break;
    case 'look':
      S.portrait = m.portrait || ''; S.gender = m.gender || ''; S.species = m.species || '';
      if (document.activeElement !== $('#species')) $('#species').value = S.species;
      $('#species').placeholder = m.auto || '';
      if (S.cats.length && !S.cats.some((c) => c.name === S.cat && c.keys.includes(S.portrait))) {
        const mine = S.cats.find((c) => c.keys.includes(S.portrait)); if (mine) S.cat = mine.name;
      }
      buildGrid(); refreshLook(); break;
  }
}

// ---------------------------------------------------------------- start
async function start() {
  try { S.index = await (await fetch('portraits/index.json?v=3')).json(); } catch { S.index = {}; }
  translate(); markProvider(); markPersona(); markTalk(); markVision(); showPage(0);
  if (host) {
    host.addEventListener('message', (e) => onMessage(e.data));
    host.postMessage('ready');
  } else demo();
}
start();

// Preview in an ordinary browser (no game): fills the window with examples.
function demo() {
  onMessage({ t: 'init', lang: navigator.language.startsWith('es') ? 'spanish' : 'english', you: 'Tú' });
  onMessage({ t: 'gallery', cats: Object.keys(CATS).map((n) => ({ name: n, keys: Object.keys(S.index).filter((k) => ({ HUM: /^hum|^human/, MAM: /^mam/, REP: /^rep/, AVI: /^avi/, ART: /^art/, MOL: /^mol/, FUN: /^fun/, PLANT: /^pla/, LITHOID: /^lith/, NECROID: /^nec/, AQUATIC: /^aqu/, TOX: /^tox/, MACHINE: /robot|^mach/, CYBERNETIC: /^cyb/, SYNTH: /^synth/, PSIONIC: /^psi/, INF: /^inf/, BIOGENESIS_CAT: /^(ant|bio)/ }[n] || /$^/).test(k)) })) });
  onMessage({ t: 'adviser', name: 'Vel Ithar', info: 'Consejero imperial\nEspecie: Mamífero\nGénero: masculino', prompt: '', persona: 1, refill: true });
  onMessage({ t: 'look', portrait: 'mam5', gender: 'male', species: '', auto: 'Mamífero' });
  onMessage({ t: 'settings', provider: 'player2', model: '', url: '', summary: 'Guardado: player2, sesión iniciada.', proactive: true, idle: 15, chance: 10, off: '' });
  onMessage({ t: 'memory', goals: '- Quiere ser un gran imperio militar conquistador.\n- Primer objetivo: someter a los Yldarana.', notes: '- 2205.03: acordamos doblar la producción de aleaciones antes de atacar.', refill: true });
  onMessage({ t: 'chat', items: [[1, 'Le escucho, soberano. ¿De qué desea hablar?'], [0, '¿Cómo va la economía?'],
    [1, 'Nuestras reservas de energía caen 13 al mes. Recomiendo una central en Talandra Primus antes de ampliar la flota.'],
    [2, 'Vel Ithar está pensando su respuesta...']] });
}
