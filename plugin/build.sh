#!/bin/bash
# Build du plugin botw-coop avec exlaunch + devkitA64.
#
# Usage (depuis un shell MSYS2) :
#   bash plugin/build.sh "<chemin du projet>"
#
# Le Makefile d'exlaunch ne supporte pas les espaces dans les chemins, et le
# dossier du projet en contient. On copie donc exlaunch + notre overlay dans un
# dossier de travail sans espace ($HOME/botwcoop-build), on compile la, puis on
# recopie le resultat dans <projet>/build/deploy.
set -euo pipefail

PROJECT="${1:?chemin du projet requis}"
PROJECT="$(cygpath -u "$PROJECT")"
# COOP_WORK : dossier de travail (un par variante de build, les objets ne sont pas compatibles).
# COOP_MAKE_ARGS : arguments make supplementaires, ex. "LOAD_KIND=AsRtld".
WORK="${COOP_WORK:-$HOME/botwcoop-build}"
TITLE_ID="01007ef00011e000"

export DEVKITPRO=/opt/devkitpro
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"

mkdir -p "$WORK"
# Copie d'exlaunch (sans son .git), puis overlay de nos fichiers par-dessus.
cp -r "$PROJECT/third_party/exlaunch/." "$WORK/"
rm -rf "$WORK/.git"
cp -r "$PROJECT/plugin/overlay/." "$WORK/"

# Les crochets du jeu dépassent les 20 trampolines de la réserve exlaunch par défaut.
SETTINGS="$WORK/source/program/setting.hpp"
sed -i 's/constexpr size_t JitSize = 0x1000;/constexpr size_t JitSize = 0x4000;/' "$SETTINGS"
grep -q 'constexpr size_t JitSize = 0x4000;' "$SETTINGS"
# Un cran trop loin : au dela de la reserve, le crochet doit echouer au lieu d'ecrire a cote.
HOOK_IMPL="$WORK/source/lib/hook/nx64/hook_impl.cpp"
sed -i 's/if(i > HookMax)/if(i >= HookMax)/' "$HOOK_IMPL"
grep -q 'if(i >= HookMax)' "$HOOK_IMPL"
# Toch vol : het spel stopt dan nog steeds (overslaan kan niet, de mod roept het origineel van sommige haken zelf aan),
# maar met de reden in het logboek.
sed -i 's/R_ABORT_UNLESS(AllocForTrampoline(&rxtrampoline, &rwtrampoline));/if (R_FAILED(AllocForTrampoline(\&rxtrampoline, \&rwtrampoline))) { Logging.Log("[botw-coop] FOUT : geen plaats meer voor haken (%d), het spel stopt hier", static_cast<int>(HookMax)); R_ABORT_UNLESS(exl::result::HookTrampolineAllocFail); }/' "$HOOK_IMPL"
grep -q 'geen plaats meer voor haken' "$HOOK_IMPL"

# Conversions de nombres de la libc sous verrou (source/program/libc_lock.cpp) : newlib partage une seule
# structure _reent entre le fil du jeu et le fil reseau (essai ganon13 : jeu fige apres corruption des
# Bigint de dtoa). Les appels du module passent par les fonctions __wrap_*.
COMMON_MK="$WORK/misc/mk/common.mk"
sed -i -E 's/^(LDFLAGS[[:space:]]*:=.*-nostartfiles)$/\1 -Wl,--wrap=snprintf,--wrap=vsnprintf,--wrap=sscanf,--wrap=vsscanf/' "$COMMON_MK"
grep -q -- '--wrap=vsscanf' "$COMMON_MK" || { echo "options --wrap non appliquees" >&2; exit 1; }

# Le .npdm est genere depuis config.json : on y met le Title ID de BOTW.
sed -i -E "s/\"title_id\": *\"0x[0-9a-fA-F]+\"/\"title_id\": \"0x${TITLE_ID}\"/" "$WORK/config.json"
# npdmtool (switch-tools 1.13) attend les champs "program_id*" et non "title_id*"
# (constate au build : "Failed to get program_id (field not present)").
sed -i -E 's/"title_id/"program_id/g' "$WORK/config.json"
grep '"program_id' "$WORK/config.json"

# En-tete de module attendu par le rtld de BOTW 1.9.0.
# Constat (NOTES 1 bis) : avec l'en-tete d'origine d'exlaunch, le premier mot du
# module est "b entrypoint" = 0x14000008 ; le rtld 1.9.0 plante avec X8=0x14000008
# et X9=0x14000002 ("b +8"). On fait donc commencer le module par "b +8", le mot
# suivant reste l'offset MOD0, et le saut vers entrypoint est place a +8.
# Desactivable avec COOP_PATCH_HEADER=0.
if [ "${COOP_PATCH_HEADER:-1}" = "1" ]; then
  CRT0="$WORK/source/lib/init/crt0.s"
  sed -i -E \
    -e '/^__module_start:/,/^entrypoint:/ s/^([[:space:]]+)b entrypoint[[:space:]]*$/\1b __coop_header_tail/' \
    -e '/^__module_start:/,/^entrypoint:/ s/^([[:space:]]+)(\.word __nx_mod0 - __module_start)[[:space:]]*$/\1\2\n__coop_header_tail:\n\1b entrypoint/' \
    "$CRT0"
  grep -q '__coop_header_tail:' "$CRT0" || { echo "patch d'en-tete non applique" >&2; exit 1; }
  sed -n '/^__module_start:/,/^entrypoint:/p' "$CRT0"
fi

cd "$WORK"
make -j8 ${COOP_MAKE_ARGS:-}

# Past elke haak in de reserve ? Een trampoline is 200 bytes. Te veel : geen bestand, want dat spel zou niet starten.
ELF="$WORK/$(basename "$WORK").elf"
HOOKS=$(aarch64-none-elf-nm "$ELF" | grep -c 'TrampolineHook.*OrigRefEvE7s_FnPtr' || true)
HOOK_ROOM=$((0x4000 / 200))
echo "haken : $HOOKS van $HOOK_ROOM"
if [ "$HOOKS" -eq 0 ] || [ "$HOOKS" -gt "$HOOK_ROOM" ]; then
  echo "te veel haken voor JitSize (of niet te tellen) : JitSize hierboven groter maken" >&2
  exit 1
fi

OUT_DIR="$PROJECT/build/${COOP_OUT:-deploy}"
mkdir -p "$OUT_DIR"
cp -f "$WORK/deploy/"* "$OUT_DIR/"
ls -la "$OUT_DIR"
