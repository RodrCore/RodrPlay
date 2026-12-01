#!/usr/bin/env bash
# Genera el keystore de firma de release, fuera del repositorio (nunca se
# commitea). Uso: tools/generate-release-keystore.sh
set -euo pipefail

DIR="$HOME/.rodrplay/android-release"
KEYSTORE="$DIR/release.keystore"
PROPS="$DIR/release.keystore.properties"
ALIAS="rodrplay"

if [ -f "$KEYSTORE" ]; then
    echo "Ya existe un keystore en $KEYSTORE -- no se sobreescribe." >&2
    echo "Si de verdad queres uno nuevo, borralo a mano primero." >&2
    exit 1
fi

mkdir -p "$DIR"
chmod 700 "$DIR"

PASS="$(openssl rand -base64 24)"

keytool -genkeypair -v \
    -keystore "$KEYSTORE" \
    -alias "$ALIAS" \
    -keyalg RSA -keysize 2048 -validity 10000 \
    -storepass "$PASS" -keypass "$PASS" \
    -dname "CN=RodrCore, OU=RodrPlay, O=RodrPlay, C=XX"

cat > "$PROPS" <<EOF
# Generado por tools/generate-release-keystore.sh -- NUNCA commitear esto.
export QT_ANDROID_KEYSTORE_PATH="$KEYSTORE"
export QT_ANDROID_KEYSTORE_ALIAS="$ALIAS"
export QT_ANDROID_KEYSTORE_STORE_PASS="$PASS"
export QT_ANDROID_KEYSTORE_KEY_PASS="$PASS"
EOF
chmod 600 "$PROPS"

echo "Keystore creado en $KEYSTORE"
echo "Credenciales en $PROPS (permisos 600, fuera del repo)."
echo "Hace un backup del directorio $DIR: si se pierde, no se puede volver a firmar una app ya publicada con esta misma identidad."
echo "Para compilar un release firmado: tools/build-apk.sh --release"
