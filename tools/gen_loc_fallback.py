"""English is the mod's base language. Stellaris shows raw keys for languages that have no file,
so this copies the English localisation into every other language folder except Spanish, which has
its own translation. Re-run after changing the English files.
Usage: python gen_loc_fallback.py <mod folder>"""
import os, sys
LOC = os.path.join(sys.argv[1], "localisation")
OTHERS = ["braz_por", "french", "german", "polish", "russian", "simp_chinese", "japanese", "korean"]
src = os.path.join(LOC, "english")
for f in os.listdir(src):
    if not f.endswith("_l_english.yml"):
        continue
    text = open(os.path.join(src, f), encoding="utf-8-sig").read()
    for lang in OTHERS:
        os.makedirs(os.path.join(LOC, lang), exist_ok=True)
        out = text.replace("l_english:", f"l_{lang}:", 1)
        name = f.replace("_l_english.yml", f"_l_{lang}.yml")
        open(os.path.join(LOC, lang, name), "w", encoding="utf-8-sig", newline="\n").write(out)
print("ok")
