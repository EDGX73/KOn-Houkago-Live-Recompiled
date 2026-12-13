# App Android pública (base 0.2)

Primer APK **público** del port: no contiene nada del juego. Es la base sobre la
que se integrará el runtime en la fase siguiente (AND-* de
`docs/BACKLOG.md`). Paquete `com.edgx73.konrecompiled`, `minSdk 26`,
`targetSdk 36`, `versionCode 200`, `versionName` leído de
`src/kon_version.h` (hoy `0.2.0`).

## Qué incluye

| Parte | Archivo | Contenido |
| --- | --- | --- |
| UI | `app/java/com/edgx73/konrecompiled/` | Activity (Java), actualizador, ZIP de partidas, receptor del instalador. |
| Recursos | `app/res/` | Textos en español, tema de plataforma e icono (se copia de `assets/branding/icon_512.png` al compilar). |
| Manifest | `app/AndroidManifest.xml` | Plantilla; el script sustituye `@KON_VERSION_CODE@` y `@KON_VERSION_NAME@`. |
| Nativo | `app/jni/kon_probe.cpp` | JNI de diagnóstico; enlaza **solo** `psprecomp_core` (MIT). |
| Licencias | `assets/licenses/` (al compilar) | Avisos MIT del port y de PSPRecomp, copiados de `LICENSE` y `third_party/PSPRecomp/LICENSE`. |
| Empaquetado | `tools/make_android_apk.py` | aapt2, javac, d8, zipalign y apksigner; sin Gradle. |
| Firma local | `config/android-test.keystore` (+ `.pass`) | Se crea en el primer build; **privada**, en `.gitignore`. |

El APK no lleva ISO, `std.cpk`, `snd.cpk`, `EBOOT.BIN`, el corpus de
`work/recompiled_corrected`, partidas ni la clave de firma. El script recorre el
ZIP final y aborta si aparece cualquiera de esos elementos. Las únicas entradas
`assets/` permitidas son los avisos MIT de `assets/licenses/`.

## Compilar

```powershell
& python tools\make_android_apk.py
```

Usa `ANDROID_HOME`/`ANDROID_NDK_HOME` (o `--sdk`, `--ndk`, `--java-home`),
`platforms/android-36`, el build-tools más reciente con todas las herramientas y
el NDK 28.2. Compila `libkon_probe.so` para `arm64-v8a` y `x86_64`, compila Java
con el `android.jar`, genera `classes.dex`, alinea y firma.

Salidas (ignoradas por Git):

```
dist/android/KOn-Houkago-Live-Recompiled-<version>-android.apk
dist/android/manifest-android.json
```

Opciones útiles: `--skip-native` (reutiliza `build/android_apk/native`),
`--abis arm64-v8a`, `--version-code 201`, `--out <carpeta>`, `--print-json`.

`manifest-android.json` publica `versionCode`, `versionName`,
`applicationId`, `abi`, `sha256`, `signature` (SHA-256 del certificado), tamaño
y las bibliotecas nativas. Es el contrato que lee la app.

## Actualizaciones

1. `GET https://api.github.com/repos/EDGX73/KOn-Houkago-Live-Recompiled/releases?per_page=20`
   en un hilo.
2. Se ignoran `draft` y `prerelease`; se toma la release más nueva que tenga a la
   vez un activo `*-android.apk` y `manifest-android.json`.
3. Se descarga el manifiesto y se compara su `versionCode` con el instalado.
4. El APK se descarga a `cacheDir`, se comprueba tamaño y SHA-256, y después
   `getPackageArchiveInfo(..., GET_SIGNING_CERTIFICATES)` (en API 26–27,
   `GET_SIGNATURES`): paquete, `versionCode` y certificado **igual al de la app
   instalada**. Una clave distinta no puede actualizar.
5. Se instala con `PackageInstaller` (`MODE_FULL_INSTALL`); el receptor muestra
   los estados en español y abre el diálogo del sistema. `REQUEST_INSTALL_PACKAGES`
   está declarado y se guía al ajuste si falta el permiso.
6. Nunca se borra `filesDir`: la descarga y las copias viven en `cacheDir`.

La firma local es de pruebas. Para publicar una actualización encima de esta, la
release debe firmarse con la misma clave; si se pierde, hay que desinstalar y
volver a instalar (se pierden los datos de la app).

## Partidas

- **Exportar**: `ACTION_CREATE_DOCUMENT` (`application/zip`) y un ZIP con
  `filesDir/userdata/` + `filesDir/config/`.
- **Importar**: `ACTION_OPEN_DOCUMENT`, validación de rutas (sin `..`, sin
  rutas absolutas, solo `userdata/` y `config/`), aviso explícito de que
  reemplaza, copia de seguridad en `cacheDir` y extracción con límite de tamaño.
  Solo se borran los hijos de `userdata` y `config`, nunca `filesDir`.

## Diagnóstico

`KonProbe.run(cacheDir)` carga `libkon_probe.so` y devuelve líneas `PASS`/`FAIL`:
decodificador Allegrex (MADD, BREAK, ADDIU, LUI, SYSCALL, NOP, JAL), memoria de
invitado y alias no cacheado, DEFLATE en memoria, registro NID, runtime y
SHA-256 (vector FIPS de `abc`). No enlaza el corpus generado.

## Emulador

```powershell
$adb = "$env:LOCALAPPDATA\Programs\android-sdk\platform-tools\adb.exe"
& $adb install -r dist\android\KOn-Houkago-Live-Recompiled-0.2.0-android.apk
& $adb shell am start -n com.edgx73.konrecompiled/.MainActivity --es action diagnostics
& $adb shell screencap -p /sdcard/kon.png
& $adb pull /sdcard/kon.png
```

`--es action update` lanza la consulta de actualizaciones; `--es action
diagnostics` ejecuta el diagnóstico al abrir. La Activity es `singleTop`, así
que el intent se entrega a la instancia abierta.

## Falta para integrar el juego

- `libkon_runtime.so` compartida (núcleo + servicios PSP portables) y
  `libkon_game.so` del jugador enlazado contra su interfaz, con `dlopen` y
  validación de kit.
- Ventana (`ANativeWindow`), presentación Vulkan (`VK_KHR_android_surface`),
  ciclo de vida, IME y entrada táctil/mandos.
- Audio AAudio, montaje de `std.cpk`/`snd.cpk` por SAF y guardado en el
  almacenamiento privado.
- Sustituir la clave de pruebas por la clave de publicación (nunca en el repo) y
  subir el APK + `manifest-android.json` a la release.
- Verificación real en el S24 Ultra (arm64) con una canción completa; el
  emulador x86_64 solo valida la app y el decodificador.
