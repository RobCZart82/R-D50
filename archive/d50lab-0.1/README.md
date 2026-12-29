# D50Lab 0.1 – D-50 2.22 / D78312G-022

Fejlesztői diagnosztika C++17 és Python 3.9 vagy újabb környezethez.

    make test
    python3 check.py /útvonal/d50.zip

A ZIP saját példányát kell megadni. A program méret és SHA-1 alapján választja ki az IC25, IC22 (2.22) és IC30 tartalmát. A PCM külön címtér. A RAM egyelőre nem marad meg kilépéskor.

A külső grafikák tervezett helye az artwork/d50 mappa. Az opcionális maker.svg, model.svg, name.svg, rear_maker.svg és rear_model.svg fájloknál jelenleg csak a fájlméretet, az XML-t és az SVG gyökérelemet vizsgáljuk. A fájlnevek saját konvenciók.

A kezdeti memóriatérkép referenciája https://github.com/mamedev/mame/blob/master/src/mame/roland/roland_d50.cpp
Az IC25 első két bájtja alapján 0x0351, az IC22 elején 0x07B9 adódik. Az első 8 KiB-on a teszt az IC25-öt használja. Az alternatív cím csak diagnosztika. A MAME ROM_COPY hatását, az EA bekötést és a bankválasztást külön ellenőrizni kell.

Következő mérföldkő a reset utáni utasítások nyomkövetése és a perifériák elérése. Nincs még CPU-végrehajtás, LCD, grafikus megjelenítés, hangmotor vagy VST3. A forráscsomag ROM-ot nem tartalmaz.
