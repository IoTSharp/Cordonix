/* Isolate all vault and profile inputs inside test_ssh.py's short-lived cwd. */
#include <wincred.h>
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "advapi32.lib")

static int ssh_fixture_write(const wchar_t *path, const char *data) {
    DWORD written = 0;
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    int ok = WriteFile(file, data, (DWORD)strlen(data), &written, NULL) && written == strlen(data);
    CloseHandle(file);
    return ok;
}

static int gate_fixture(const char *target) {
    wchar_t alias[160], cwd[1024];
    char secret[256] = {0}, encoded[2048], vault[8192], profiles[4096];
    static unsigned char salt[] = "usm-gateshell-ssh:v1";
    DATA_BLOB scope = {sizeof(salt)-1u, salt}, plain = {0}, cipher = {0};
    PCREDENTIALW credential = NULL;
    DWORD bytes = sizeof(encoded);
    cdx_json input = {0};
    int port, node, ok = 0;
    DWORD n = GetCurrentDirectoryW(_countof(cwd), cwd);
    if (!n || n >= _countof(cwd) || !wcsstr(cwd, L"\\build\\cordonix-ssh-fixture-") ||
        !GetEnvironmentVariableW(L"CDX_FIXTURE_ALIAS", alias, _countof(alias)) ||
        wcsncmp(alias, L"cordonix-ssh-fixture-", wcslen(L"cordonix-ssh-fixture-"))) return 0;
    if (!cdx_json_parse(&input, target, strlen(target)) || !string_is(&input, 0, "host", "127.0.0.1") ||
        (node = cdx_json_get(&input, 0, "port")) < 0 || input.nodes[node].type != CDX_JSON_NUMBER) goto done;
    port = (int)input.nodes[node].number;
    if (port <= 0 || port > 65535 || !CredReadW(alias, CRED_TYPE_GENERIC, 0, &credential)) goto done;
    plain.pbData = (BYTE *)secret;
    plain.cbData = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, (wchar_t *)credential->CredentialBlob,
                                      (int)(credential->CredentialBlobSize / 2u), secret, sizeof(secret), NULL, NULL);
    if (!plain.cbData || !CryptProtectData(&plain, NULL, &scope, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &cipher) ||
        !CryptBinaryToStringA(cipher.pbData, cipher.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded, &bytes)) goto done;
    if (sprintf_s(vault, sizeof(vault), "[{\"Name\":\"lab\",\"UserName\":\"fixture\",\"ProtectedPassword\":\"%s\"},"
        "{\"Name\":\"asset-192.0.2.7\",\"UserName\":\"fixture\",\"ProtectedPassword\":\"%s\"},"
        "{\"Name\":\"root-192.0.2.7\",\"UserName\":\"root\",\"ProtectedPassword\":\"%s\"}]", encoded, encoded, encoded) < 0) goto done;
    (void)strcpy_s(profiles, sizeof(profiles), "{");
    for (int i = 17; i <= 21 && GetTickCount64() < deadline; ++i) {
        size_t pos = strlen(profiles);
        if (sprintf_s(profiles + pos, sizeof(profiles) - pos,
            "%s\"lab%d\":{\"backend\":\"native\",\"route\":\"gateshell\",\"proxy\":\"direct\","
            "\"bastion\":{\"host\":\"127.0.0.1\",\"port\":%d,\"credential\":\"lab\"},"
            "\"target\":{\"host\":\"192.0.2.7\",\"credential\":\"asset-192.0.2.7\"},"
            "\"interaction\":{\"asset_index\":\"0%d\",\"su_credential\":\"root-192.0.2.7\"}}",
            i == 17 ? "" : ",", i, port, i) < 0) goto done;
    }
    (void)strcat_s(profiles, sizeof(profiles), "}");
    ok = CreateDirectoryW(L".codex", NULL) && CreateDirectoryW(L".codex\\secrets", NULL) &&
        CreateDirectoryW(L".codex\\secrets\\usm-gateshell-ssh", NULL) && CreateDirectoryW(L".cordonix", NULL) &&
        CreateDirectoryW(L".ssh", NULL) && CopyFileW(L"known hosts", L".ssh\\known_hosts", TRUE) &&
        ssh_fixture_write(L".codex\\secrets\\usm-gateshell-ssh\\credentials.json", vault) &&
        ssh_fixture_write(L".cordonix\\ssh-profiles.json", profiles) && SetEnvironmentVariableW(L"USERPROFILE", cwd);
done:
    if (credential) CredFree(credential);
    if (cipher.pbData) LocalFree(cipher.pbData);
    SecureZeroMemory(secret, sizeof(secret));
    cdx_json_free(&input);
    return ok;
}

static void gate_cases(wire_client *client, int pilot) {
    static const char *const kinds[] = {NULL, "asset_mismatch", "bastion_access_denied", "uid_not_root", "prompt_repeated"};
    for (unsigned i = 0; i < (pilot ? 1u : 5u) && GetTickCount64() < deadline; ++i) {
        cdx_json data = {0};
        char args[340];
        (void)sprintf_s(args, sizeof(args), "{\"profile\":\"lab%u\",\"action\":\"execute\",\"require_root\":true,"
            "\"timeout_ms\":5000,\"script\":\"printf receipt; exit 7\\n\"}", 17u + i);
        int ok = tool_call(client, "ssh", args, total + 1u, &data) &&
            string_is(&data, 0, "backend", "native") && bool_is(&data, "bastion_ssh_verified", 1) &&
            bool_is(&data, "target_ssh_verified", 0) && bool_is(&data, "cleanup_complete", 1);
        if (!i) ok = ok && bool_is(&data, "asset_selected", 1) && bool_is(&data, "root_verified", 1) &&
            string_is(&data, 0, "remote_outcome", "known") && number_is(&data, "exit_code", 7) &&
            string_is(&data, 0, "stdout", "receipt") && !strstr(data.source, "Password:") && !strstr(data.source, "fixture-");
        else ok = ok && string_is(&data, 0, "error_kind", kinds[i]) &&
            bool_is(&data, "root_verified", 0) && string_is(&data, 0, "remote_outcome", "not_run");
        record(i ? kinds[i] : "GateShell DPAPI selects exact asset, verifies UID and isolates receipt", ok);
        if (!ok && data.source) fprintf(stderr, "GateShell fixture: %.420s\n", data.source);
        cdx_json_free(&data);
        if (!ok) break;
    }
}
