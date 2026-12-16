# Sourced by the platform builds. Keep FINAL's existing output names.
GAME=${GAME:-perfect}
case "$GAME" in
    perfect)  suffix=; title=FINAL ;;
    nonbiri) suffix=-nonbiri; title=Ryojohen ;;
    *) echo "GAME must be perfect or nonbiri" >&2; exit 2 ;;
esac
export GAME
binary=${GAME}_recomp
package=ddg-recomp$suffix
