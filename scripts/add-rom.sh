#!/bin/sh
set -e

if [ $# -lt 2 ]; then
    echo "Uso: $0 <snes|gba|gbc|gb|ps1|md|sms|gg|nes> <caminho-da-rom-ou-zip> [nome-exibicao] [capa.png|jpg]"
    echo "Exemplo: $0 ps1 ~/Downloads/Castlevania.chd \"Castlevania SOTN\" ~/Downloads/cover.jpg"
    exit 1
fi

SYS="$1"
SRC="$2"
TITLE="$3"
COVER="$4"

case "$SYS" in
    snes) CORE="snes9x2010_libretro.so";       EDITION="SNES" ;;
    gba)  CORE="mgba_libretro.so";             EDITION="Game Boy Advance" ;;
    gbc)  CORE="mgba_libretro.so";             EDITION="Game Boy Color" ;;
    gb)   CORE="mgba_libretro.so";             EDITION="Game Boy" ;;
    ps1)  CORE="pcsx_rearmed_libretro.so";     EDITION="PlayStation" ;;
    md)   CORE="genesis_plus_gx_libretro.so";  EDITION="Mega Drive" ;;
    sms)  CORE="genesis_plus_gx_libretro.so";  EDITION="Master System" ;;
    gg)   CORE="genesis_plus_gx_libretro.so";  EDITION="Game Gear" ;;
    nes)  CORE="fceumm_libretro.so";           EDITION="NES" ;;
    *)
        echo "Sistema nao suportado: $SYS (use snes, gba, gbc, gb, ps1, md, sms, gg ou nes)" >&2
        exit 1
        ;;
esac

if [ ! -f "$SRC" ]; then
    echo "Arquivo nao encontrado: $SRC" >&2
    exit 1
fi

BASE="$(basename "$SRC")"
STEM="${BASE%.*}"
[ -z "$TITLE" ] && TITLE="$STEM"
SLUG="$(printf '%s' "$TITLE" | tr '[:upper:]' '[:lower:]' | sed -E 's/[^a-z0-9]+/-/g; s/^-|-$//g')"

if [ -d /run/media/auank/AMAORI ]; then
    OUT="/run/media/auank/AMAORI/games/$SLUG"
else
    OUT="$HOME/ports/games-staging/$SLUG"
fi

mkdir -p "$OUT/saves"

case "$SRC" in
    *.zip|*.ZIP)
        unzip -o -j "$SRC" -d "$OUT"
        ROM="$(find "$OUT" -maxdepth 1 -type f \( -iname '*.sfc' -o -iname '*.smc' -o -iname '*.gba' -o -iname '*.gbc' -o -iname '*.gb' -o -iname '*.nes' -o -iname '*.md' -o -iname '*.bin' -o -iname '*.gen' -o -iname '*.sms' -o -iname '*.gg' -o -iname '*.cue' -o -iname '*.chd' -o -iname '*.pbp' -o -iname '*.iso' \) | head -n 1)"
        ;;
    *)
        cp "$SRC" "$OUT/$BASE"
        ROM="$OUT/$BASE"
        ;;
esac

if [ -z "$ROM" ] || [ ! -f "$ROM" ]; then
    echo "ERRO: nenhuma ROM suportada encontrada!" >&2
    exit 1
fi
ROM_NAME="$(basename "$ROM")"

if [ -n "$COVER" ] && [ -f "$COVER" ]; then
    EXT="${COVER##*.}"
    cp "$COVER" "$OUT/cover.$(printf '%s' "$EXT" | tr '[:upper:]' '[:lower:]')"
fi

cat > "$OUT/metadata.json" <<EOF
{
    "title": "$TITLE",
    "developer": "",
    "genre": "$EDITION",
    "edition": "$EDITION",
    "description": ""
}
EOF

cat > "$OUT/launch.sh" <<EOF
#!/bin/sh
DIR="\$(cd "\$(dirname "\$0")" && pwd)"
exec /opt/amaori/engines/amaori-retro \\
    /opt/amaori/engines/$CORE \\
    "\$DIR/$ROM_NAME" \\
    "\$DIR/saves"
EOF
chmod +x "$OUT/launch.sh"

echo "OK! Jogo adicionado em: $OUT"
[ -d /run/media/auank/AMAORI ] || echo "(SD nao montado: salvo em staging; sera copiado ao rodar install-to-sd.sh)"
