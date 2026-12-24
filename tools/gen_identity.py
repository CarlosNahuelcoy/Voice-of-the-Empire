"""Genera common/scripted_effects/vote_identity_effects.txt a partir de los archivos del juego.

El efecto vote_log_identity escribe en game.log una línea VOTE;id;<tipo>;<clave> por cada ética,
cívico, origen, autoridad, clase de especie y rasgo de especie que tenga el imperio. Así la DLL sabe
la "historia" del imperio sin leer la memoria del juego. Volver a ejecutar tras cada parche.
"""
import os, re, sys
G = sys.argv[1]; OUT = sys.argv[2]

def top_keys(path, prefix=None):
    keys = []
    for f in sorted(os.listdir(path)):
        if not f.endswith(".txt"): continue
        txt = open(os.path.join(path, f), encoding="utf-8-sig", errors="replace").read()
        txt = re.sub(r"#[^\n]*", "", txt)
        depth = 0; i = 0
        for m in re.finditer(r"[{}]|^([A-Za-z0-9_@\-]+)\s*=", txt, re.M):
            if m.group(0) == "{": depth += 1
            elif m.group(0) == "}": depth -= 1
            elif depth == 0 and m.group(1):
                k = m.group(1)
                if k.startswith("@"): continue
                if prefix is None or k.startswith(prefix): keys.append(k)
    return list(dict.fromkeys(keys))

ethics = [k for k in top_keys(f"{G}/common/ethics") if k.startswith("ethic_") and k != "ethic_categories"]
civ_all = top_keys(f"{G}/common/governments/civics")
civics = [k for k in civ_all if k.startswith("civic_")]
origins = [k for k in civ_all if k.startswith("origin_")]
auths = top_keys(f"{G}/common/governments/authorities", "auth_")
classes = [k for k in top_keys(f"{G}/common/species_classes") if not k.startswith("PRE_") and not k.endswith("_")]
traits = []
tr_dir = f"{G}/common/traits"
for f in sorted(os.listdir(tr_dir)):
    if not f.endswith(".txt") or "leader" in f or "admiral" in f or "general" in f or "governor" in f or "scientist" in f or "ruler" in f or "paragon" in f or "ambassador" in f or "delegate" in f or "subclass" in f or "documentation" in f:
        continue
    txt = re.sub(r"#[^\n]*", "", open(os.path.join(tr_dir, f), encoding="utf-8-sig", errors="replace").read())
    depth = 0
    for m in re.finditer(r"[{}]|^([A-Za-z0-9_]+)\s*=", txt, re.M):
        if m.group(0) == "{": depth += 1
        elif m.group(0) == "}": depth -= 1
        elif depth == 0 and m.group(1) and m.group(1).startswith("trait_"): traits.append(m.group(1))
traits = list(dict.fromkeys(traits))

L = ["# GENERADO por tools/gen_identity.py desde Stellaris 4.6.2. No editar a mano.",
     "# Escribe la identidad del imperio (ámbito: país) en game.log para la DLL.", "",
     "vote_log_identity = {",
     '\tlog = "VOTE;id_begin"']
def block(kind, trig, keys):
    for k in keys:
        L.append(f'\tif = {{ limit = {{ {trig} = {k} }} log = "VOTE;id;{kind};{k}" }}')
block("ethic", "has_ethic", ethics)
block("authority", "has_authority", auths)
block("civic", "has_civic", civics)
block("origin", "has_origin", origins)
block("class", "is_species_class", classes)
L.append("\tfounder_species = {")
for k in traits:
    L.append(f'\t\tif = {{ limit = {{ has_trait = {k} }} log = "VOTE;id;trait;{k}" }}')
L.append("\t}")
L += ['\tif = { limit = { is_gestalt = yes } log = "VOTE;id;flag;gestalt" }',
      '\tif = { limit = { is_machine_empire = yes } log = "VOTE;id;flag;machine" }',
      '\tif = { limit = { is_hive_empire = yes } log = "VOTE;id;flag;hive" }',
      '\tif = { limit = { is_megacorp = yes } log = "VOTE;id;flag;megacorp" }',
      '\tif = { limit = { is_at_war = yes } log = "VOTE;id;flag;at_war" }',
      '\tlog = "VOTE;id_end"', "}", ""]
os.makedirs(os.path.dirname(OUT), exist_ok=True)
open(OUT, "w", encoding="utf-8", newline="\n").write("\n".join(L))
print(len(ethics), "éticas,", len(auths), "autoridades,", len(civics), "cívicos,", len(origins), "orígenes,", len(classes), "clases,", len(traits), "rasgos")
