@echo off
setlocal
cd /d "%~dp0.."
call eng\msvc-env.cmd
if errorlevel 1 exit /b %errorlevel%
if not exist build\ssh mkdir build\ssh
set "ossl=build\ssh-deps\installed\x64-windows-static"
if not defined CDX_SSH_CRYPTO set "CDX_SSH_CRYPTO=auto"
if /i "%CDX_SSH_CRYPTO%"=="auto" (
  if exist "%ossl%\lib\libcrypto.lib" (set "CDX_SSH_CRYPTO=hybrid") else (set "CDX_SSH_CRYPTO=wincng")
)
set "ssh_sources=bcrypt_pbkdf channel comp chacha cipher-chachapoly crypt global keepalive kex knownhost mac misc packet pem poly1305 publickey scp session sftp transport userauth userauth_kbd_packet version wincng"
set "ssh_flags=/nologo /TC /std:c11 /W3 /WX /O2 /MT /utf-8 /DLIBSSH2_STATIC /DLIBSSH2_WINCNG /DLIBSSH2_ECDSA_WINCNG /DLIBSSH2_NO_ZLIB /DWIN32_LEAN_AND_MEAN /Iinclude /Ithird_party\libssh2\include /Ithird_party\libssh2\src"
set "hostkey=third_party\libssh2\src\hostkey.c"
set "crypto_lib="
if /i "%CDX_SSH_CRYPTO%"=="hybrid" (
  if not exist "%ossl%\include\openssl\evp.h" goto missing
  if not exist "%ossl%\lib\libcrypto.lib" goto missing
  set "hostkey=src\cdx-core\ssh_ed25519.c"
  set "ssh_flags=%ssh_flags% /DCDX_SSH_ED25519 /I%ossl%\include"
  set "crypto_lib=%ossl%\lib\libcrypto.lib"
) else if /i not "%CDX_SSH_CRYPTO%"=="wincng" (
  echo CDX_SSH_CRYPTO must be auto, wincng or hybrid. 1>&2
  exit /b 2
)
echo Native SSH provider %CDX_SSH_CRYPTO%
for %%S in (%ssh_sources%) do (
  cl.exe %ssh_flags% /Fobuild\ssh\%%S.obj /c third_party\libssh2\src\%%S.c
  if errorlevel 1 exit /b 1
)
cl.exe %ssh_flags% /Fobuild\ssh\hostkey.obj /c %hostkey%
if errorlevel 1 exit /b 1
cl.exe %ssh_flags% /Fobuild\ssh\agent.obj /c src\cdx-core\ssh_agent_win32.c
if errorlevel 1 exit /b 1
cl.exe %ssh_flags% /Fobuild\ssh\crypto.obj /c src\cdx-core\ssh_wincng.c
if errorlevel 1 exit /b 1
lib.exe /nologo /OUT:build\ssh\libssh2.lib build\ssh\*.obj %crypto_lib%
exit /b %errorlevel%
:missing
echo Missing project-local static OpenSSL. See docs\native-ssh.md for the vcpkg install command. 1>&2
exit /b 2
