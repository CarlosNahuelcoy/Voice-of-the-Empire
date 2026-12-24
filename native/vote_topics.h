// Which of the rules a question needs. The adviser knows some thirty paragraphs of rules, and a small model given
// all of them at once mixes them up: it is given the ones its question is about, right before it answers.
// When nothing is recognised (or the question is a general one) it gets them all, as always.
#pragma once
#include <string>
#include <vector>
#include <algorithm>

namespace topics {

// `begins`: how the paragraph starts. `words`: beginnings of words, without accents, that call for it; one that ends
// in a space is a whole word, "one+other" asks for both, and one with ~ before it counts little and does not call for it alone.
struct Topic { const char* begins; const char* words; };
static const Topic kTopics[] = {
    { "Research:", "~llego|~reach|~get to|~crucero|~cruiser|~acoraz|~battleship|tecnolog|technolog|investig|research|carta |cartas |card |cards |~ciencia|~science|fisica|physics|ingenieria|engineering|~sociedad|~society" },
    { "People:", "~lider|~leader|cientific|scientist|comandante|commander|almirant|admiral|gobernador|governor" },
    { "Envoys:", "conozco|conocer|encontrar+imperio|encuentro+imperio|meet+empire|find+empires|enviad|envoy|espi|spy |spies|embajador|ambassad|infiltr|primer contacto|first contact" },
    { "Other empires:", "inteligencia de|intel |espi|spy |spies|que tan fuerte|how strong|mas fuerte|stronger|~poder|~power|~flota enem|~enemy fleet|~vecin|~neighb" },
    { "Worlds", "alojam|comida|food|aliment|crec|grow|viviend|vivir|housing|servicios|amenit|estab|stabil|unstable|crim|desviac|devian|revuel|rebel|rebeli|unrest|revolt|desempl|unemploy|desocup|parados|trabajo|empleo|puestos de|jobs|job |feliz|felic|happi|descontent|poblacion|populat|habitantes|pobladores|pops|pop |~drones|reasent|reubic|resettl|~colmena|~hive|~planet|~mundo|~world" },
    { "Growth:", "crec|grow|poblacion|populat|habitantes|pops|clona|clone|~robot|cuantas colon|how many colon|~coloni" },
    { "Building a world:", "~constru|~build|edific|distrit|district|zona |zone|ranura|slot|especializ|speciali|designac|designat|automatiz|automat|ascenso colonial|colony ascen|planet|mundo|world|coloni|colony" },
    { "Production.", "energ|mineral|comida|food|aliment|aleacion|alloy|bienes de|consumer|goods|unidad |unity|raros|rare res|mota|mote|gases|gas |cristal|crystal|metal |zro|materia osc|dark matter|nanit|produc|generador|generator|industri|fundic|foundr|terraform|econom|recurso|resource" },
    { "Shortages:", "sin comida|sin energ|sin mineral|sin alea|falta|escas|negativ|deficit|quedando sin|quedo sin|run out|running out|out of|shortage|perdiendo|losing|bancarrot|bankrupt|agot|econom|~crisis" },
    { "Trade is", "comerci|trade|trading|mercad|market|compr|buy|vend|sell|econom|sobra|surplus|excess|excedent|intercambi|exchange|~energ|~sin comida|~sin energ|~falta" },
    { "Empire size:", "tamano|empire size|sprawl|extens|demasiado grande|too big|too large|too many|cuantas colon|how many colon|~expand|administrativ|~coloni" },
    { "Influence:", "influ|rival|reclam|claim|faccion|faction|avanzad|outpost|primer contacto|first contact|proyeccion|projection" },
    { "Edicts:", "edict|subsid|decret|~sobra|~gast|~spend|~energ|~unidad |~unity|~econom" },
    { "Traditions and", "tradic|tradit|arbol|trees|tree |ventaja|perk|ascen|~unidad |~unity" },
    { "Perks still", "become the crisis|ser la crisis|en la crisis|ventaja|perk|arcolog|ecumen|coloso|coloss|nemesis|cosmogen|maravilla|wonders|prerrog|prerog|~ascen" },
    { "Ascension paths:", "ascen|psion|psiq|psychic|cibern|cyborg|cybern|sintetic|synthetic|genetic|biomorf|biomorph|biolog|virtualid|virtuality|modularid|modularity|nanotec|nanotech|sudario|shroud|transform" },
    { "Leaders and", "lider|leader|cientific|scientist|general |generales|almirant|admiral|comandante|commander|oficial|official|gobernador|governor|consejo|council|agenda|reform|gobierno|government|principio|civic|etica|ethic|politica|policy|policies|~faccion|~faction|contrat|hire|recluto un l" },
    { "Colonies:", "conozco|conocer|encontrar+imperio|encuentro+imperio|meet+empire|find+empires|coloni|colony|settle|explor|avanzad|outpost|anomal|expand|habitab|nave cient|naves cient|science ship|constructora|construction ship|primer contacto|first contact|survey|escane" },
    { "Fleets:", "flota|fleet|naves|nave |ships|ship |corbet|corvet|fragata|frigate|destructor|destroyer|crucero|cruiser|acoraz|battleship|titan|naval|limite de mando|command limit|astiller|shipyard|proteg|protect|defend|defens|defence|~manten|~upkeep" },
    { "Ship design:", "disen|design|arma |armas|weapon|escudo|shield|blindaj|armour|armor|torped|missil|misil|laser|cinetic|kinetic|plasma|canon|cannon|component|combat|corbet|corvet|crucero|cruiser|acoraz|battleship|~naves|~flota|~fleet|~ships|~guerra|~war " },
    { "Starbases:", "me atac|nos atac|a atacarme|van a atacar|will attack|attack us|attack me|base estelar|bases estelar|starbase|starhold|bastion|ciudadela|citadel|fondeader|anchorage|astiller|shipyard|defend|defens|defence|proteg|protect|fronter|border|pirat|inhibi|estacion|station|plataforma|platform|modulo|module" },
    { "Travel:", "hiperrel|hyper rel|relay|agujero|wormhole|portal|gateway|salto|jump|viaj|travel|mas rapido|faster|ruta|route" },
    { "War.", "guerra|war |wars|atac|attack|invad|invas|ejercit|army|armies|conquist|conquer|reclam|claim|casus|bombard|subyug|subjug|tropa|troop|desembarc|enemig|enemy|humill|humiliat|tregua|truce" },
    { "War:", "guerra|war |atac|attack|invad|invas|ejercit|army|armies|reconquist|recuper|retake|tropa|troop|~enemig|~enemy|~flota|~fleet" },
    { "Ending", "guerra|war |paz |peace|statu quo|status quo|estatus quo|rendir|rendic|rindo|rinda|surrender|agotamiento|exhaustion|~termin|~acab|~end |~perd|~losing|~gan|~win" },
    { "Treaties.", "tratad|treat|pacto|pact|embajad|embass|opinion|confianza|trust|aliad|ally |allies|alianza|alliance|diplom|migrac|migrat|relacion|relation|amig|friend|fronteras cerr|closed border|abran|regalo|gift|vecin|neighb|agresion|aggression|garant|guarant|rival|~comerciar|~fronter|~border" },
    { "Help in war:", "me atac|nos atac|a atacar|will attack|attack us|attack me|proteg|protect|defend|defens|defence|aliad|ally |allies|ayud|help|garant|guarant|unirse|join|pacto defens|defensive pact|~guerra|~war " },
    { "Federations:", "federac|federat|comunidad gal|galactic comm|resoluc|resolution|custodi|guardian|emperador|emperor|emporio|imperium|senado|senate|voto|votar|vote|peso diplom|diplomatic weight|consejo gal|galactic council" },
    { "Subjects:", "vasall|vassal|subdit|subject|tribut|integrar|integrat|overlord|senor feudal|protectorad|subyug|subjug" },
    { "Slaves:", "esclav|slave|refugi|refugee|purg|desplaz|displac|robot|derechos|rights|ciudadan|citizen|especie|species|xeno" },
    { "Great works:", "megaestruct|megastruct|megaingen|mega engin|mega eng|dyson|anillo|ring world|ringworld|habitat|nexo de|science nexus|horno de arco|arc furnace|esfera|sphere|enjambre|swarm|~ruina|~ruin|maravilla|wonders|megastiller|~portal" },
    { "End of the match:", "ganar|gano|win |winning|victoria|victory|puntuac|puntos|score|reliqu|relic|final de la partida|end of the game" },
    { "End-game crisis:", "crisis|prethoryn|azote|scourge|contingenc|contingency|inesperados|unbidden|cetana|endgame|end game|fin de partida|juego tardio" },
    { "Other dangers:", "caido|caidos|fallen|despert|despiert|awaken|awake|khan|kan |l gate|portal l|portales l|cluster|nanit|guerra en el cielo|war in heaven|~peligro|~danger|~amenaz|~threat" },
    { "The game itself:", "reliqu|relic|excavac|dig site|precurs|logro|achievement|ironman|hierro|lag |lento|slow|configur|setup|settings" },
};

// Lower case, without accents, only letters and digits, one space between words and around them.
inline std::string Plain(const std::string& in) {
    std::string o = " ";
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = in[i]; char w = 0;
        if (c == 0xC3 && i + 1 < in.size()) {
            unsigned char d = (unsigned char)in[++i] | 0x20;
            w = d >= 0xA0 && d <= 0xA6 ? 'a' : d == 0xA7 ? 'c' : d >= 0xA8 && d <= 0xAB ? 'e' : d >= 0xAC && d <= 0xAF ? 'i' : d == 0xB1 ? 'n'
              : (d >= 0xB2 && d <= 0xB6) || d == 0xB8 ? 'o' : d >= 0xB9 && d <= 0xBC ? 'u' : 0;
        } else if (c < 0x80) w = c >= 'A' && c <= 'Z' ? (char)(c + 32) : (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? (char)c : 0;
        if (w) o += w; else if (o.back() != ' ') o += ' ';
    }
    if (o.back() != ' ') o += ' ';
    return o;
}

inline int Score(const std::string& plain, const char* words, bool& called) {
    int n = 0; std::string all = words;
    for (size_t a = 0; a < all.size();) {
        size_t b = all.find('|', a); if (b == std::string::npos) b = all.size();
        bool weak = all[a] == '~', all_in = true; int parts = 0; std::string w = all.substr(a + weak, b - a - weak); a = b + 1;
        for (size_t c = 0; c <= w.size() && all_in; ++parts) {   // "one+other": both must be there
            size_t d = w.find('+', c); if (d == std::string::npos) d = w.size();
            all_in = plain.find(" " + w.substr(c, d - c)) != std::string::npos; c = d + 1;
        }
        if (all_in) { n += weak ? 1 : parts > 1 || w.find(' ') < w.size() - 1 ? 5 : 3; if (!weak) called = true; }
    }
    return n;
}

// "What now?": a question about everything, not about what was being said.
inline bool General(const std::string& question) {
    std::string plain = Plain(question); bool called = false;
    if (plain.size() < 3) return false;
    Score(plain, "ahora|now |recomiend|recommend|sugier|suggest|deberia|should|debo |next |siguiente|priori|consejo|advice|advise|informe|report|resum|summar|situacion|situation|imperio|empire|como vamos|how are we|hola|hello|hi ", called);
    return called;
}

// The paragraphs of `rules` that `question` is about, the most fitting last (nearest to the answer); empty if none is recognised.
inline std::string Pick(const std::string& rules, const std::string& question, size_t limit = 9000) {
    std::vector<std::string> text; std::vector<int> which;
    for (size_t a = 0; a < rules.size();) {
        size_t b = rules.find('\n', a); if (b == std::string::npos) b = rules.size();
        std::string line = rules.substr(a, b - a); a = b + 1;
        if (line.empty()) continue;
        int t = -1;
        for (int i = 0; i < (int)(sizeof(kTopics) / sizeof(*kTopics)); ++i) if (line.rfind(kTopics[i].begins, 0) == 0) { t = i; break; }
        if (t < 0 && !text.empty()) text.back() += "\n" + line;   // a paragraph in two parts
        else { text.push_back(line); which.push_back(t); }
    }
    std::string plain = Plain(question);
    std::vector<std::pair<int, size_t>> found;
    for (size_t i = 0; i < text.size(); ++i) {
        if (which[i] < 0) continue;
        bool called = false; int n = Score(plain, kTopics[which[i]].words, called);
        if (called || n > 1) found.push_back({ n, i });
    }
    std::stable_sort(found.begin(), found.end(), [](const std::pair<int, size_t>& x, const std::pair<int, size_t>& y) { return x.first > y.first; });
    std::string out; size_t used = 0; bool any = false;
    for (auto& f : found) {
        if (any && used + text[f.second].size() > limit) continue;
        out = text[f.second] + "\n" + out; used += text[f.second].size(); any = true;
    }
    return out;
}

}
