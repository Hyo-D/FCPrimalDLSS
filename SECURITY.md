# Is this safe? What the mod and its installer do

*[Español más abajo](#español)*

It is right to be careful with a DLL and a script from someone you don't know. This page says exactly what they do, so that you
can check it. You can also do every step by hand.

## Why a script downloads files
DLSS and frame generation are NVIDIA's software with NVIDIA's own licence. The ZIP on GitHub holds only the mod, and
`get_nvidia_files.bat` saves you from collecting NVIDIA's seven files by hand. NVIDIA's licence does not allow sharing the files by
themselves, but it does as part of an application. The ZIP on [Nexus Mods](https://www.nexusmods.com/farcryprimal/mods/48) has them in it,
unmodified, with their licences, and no script.

## What `get_nvidia_files.bat` does
It starts [`primal_dlaa\get_nvidia_files.ps1`](installer/get_nvidia_files.ps1). Both are plain text; open them in Notepad and read them.

1. It shows what it will do and asks once. If you say no, nothing changes.
2. It downloads only from two of NVIDIA's own repositories, over HTTPS:
   [NVIDIA/DLSS](https://github.com/NVIDIA/DLSS/tree/v310.9.16) and
   [NVIDIA-RTX/Streamline](https://github.com/NVIDIA-RTX/Streamline/releases/tag/v2.14.16).
   Streamline is a ZIP of 263 MB, and the script reads only the parts with the six files that are needed (5 MB).
3. It checks each file twice before it copies it: the SHA-256 must match the table below, and the digital signature must be
   valid and from NVIDIA Corporation. Otherwise that file is not used, and the script stops.
4. It copies them into the game's folder `bin`. A file that is already there is never replaced.

It does **not** ask for administrator rights, change Windows settings, start with Windows, install anything elsewhere, or send
anything about you. As with any download, GitHub sees your IP address.

**`ExecutionPolicy Bypass`:** by default, Windows does not run PowerShell scripts at all. This option allows this one script, this one time. The setting
of your PC stays as it is. Malware uses the same option, so an antivirus may ask; that is why the script is short and readable.

**"Windows protected your PC":** Windows shows this for files from the internet whose author has no paid certificate. It has not
found anything, but it can't vouch for the file either. If you prefer not to run it, copy the files by hand.

## By hand instead
Download the files from the two NVIDIA pages above, and compare them in PowerShell with `Get-FileHash <file>`:

| File | Goes into | SHA-256 |
|---|---|---|
| `nvngx_dlss.dll` | `bin` | `d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e` |
| `sl.interposer.dll` | `bin\primal_dlaa\framegen` | `b1d7395aebd7b9722841d64dcf7433680020b6a8e421f851c16d5ba0c2182edf` |
| `sl.common.dll` | `bin\primal_dlaa\framegen` | `38eea3b4209afc455636ea372b5933d65fcc13becec6c84d101dcfc4d8648f75` |
| `sl.dlss_g.dll` | `bin\primal_dlaa\framegen` | `3ed9538df724993bea8a050195a6a78b9c8c8a566d5b05ade477aab3c390e90f` |
| `sl.reflex.dll` | `bin\primal_dlaa\framegen` | `443577e869352436ff7ec8f4d9c90418d3e95368436ce219261e0f4f07a38122` |
| `sl.pcl.dll` | `bin\primal_dlaa\framegen` | `5698c38e722318681f215c9fe68e45b9bedd51378acc699d8eee26e961e57770` |
| `nvngx_dlssg.dll` | `bin\primal_dlaa\framegen` | `8d59d49b36410dd6b62fef2503a5871d347415bd85d943fa0848563a95dd50c7` |

The last six are only for frame generation. They are in the folder `bin\x64` of the Streamline ZIP.

## What the mod itself (`dinput8.dll`) does
- The game loads it because it has the name of a Windows file (`dinput8.dll`) and lies next to the game. It passes the game's calls on to the real one.
- It works only inside the game: it changes how the picture is drawn, and reads the mouse and keyboard for its menu.
- It writes into `bin\primal_dlaa` (settings, log), and for DLSS into the game's `GamerProfile.xml`. There it adds three settings
  at the start and removes them with the first frame. A backup is in `bin\primal_dlaa`.
- The mod's own code has no network functions. NVIDIA's files are NVIDIA's software with NVIDIA's terms.
- It is not signed. The SHA-256 of each ZIP is in its release notes, and you can [build the DLL yourself](README.md#build).

## Found a security problem?
Please open an issue. If it should not be public yet, use *Security > Report a vulnerability* if it is offered there, or open an issue without the details
and ask for a contact.

## Español
**Por qué hay un script:** DLSS y el frame generation son software de NVIDIA, con su propia licencia. El ZIP de GitHub solo lleva el mod. La licencia no
permite repartir los archivos sueltos, pero sí como parte de una aplicación: el ZIP de [Nexus Mods](https://www.nexusmods.com/farcryprimal/mods/48) los incluye, sin modificar, con sus licencias y sin script.
`get_nvidia_files.bat` te ahorra reunir siete archivos a mano.

**Qué hace:** inicia `primal_dlaa\get_nvidia_files.ps1`. Los dos son texto normal que puedes leer con el Bloc de notas.
1. Te explica lo que hará y te pregunta una vez. Si dices que no, no cambia nada.
2. Descarga solo de las dos páginas oficiales de NVIDIA en GitHub enlazadas arriba.
3. Comprueba cada archivo dos veces antes de copiarlo: que su SHA-256 sea el de la tabla y que la firma digital sea válida y de NVIDIA. Si no, no lo usa y se detiene.
4. Los copia en la carpeta `bin` del juego. Nunca reemplaza un archivo que ya esté ahí.

**Qué no hace:** no pide permisos de administrador, no cambia ajustes de Windows, no instala nada en otro sitio y no envía datos tuyos. Como en
cualquier descarga, GitHub ve tu dirección IP.

**`ExecutionPolicy Bypass`:** Windows no ejecuta scripts de PowerShell por defecto. Esa opción permite solo este script y solo esta vez; el ajuste de tu PC no cambia.

**«Windows protegió su PC»:** aparece con archivos de internet cuyo autor no tiene un certificado de pago. No significa que haya encontrado algo, pero
tampoco lo garantiza. Si prefieres no ejecutarlo, copia los archivos a mano con la tabla de arriba.

**El mod (`dinput8.dll`)** solo actúa dentro del juego. Escribe en `bin\primal_dlaa` y, para DLSS, añade tres ajustes a `GamerProfile.xml` que quita con el
primer frame. Su código no tiene funciones de red. No está firmado, pero puedes compilarlo tú y comparar el SHA-256 del ZIP con el de las notas.
