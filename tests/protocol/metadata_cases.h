/* Two stored entries, "a" containing x and an empty UTF-8 entry named 中. */
static const unsigned char metadata_zip[] =
    "PK\x03\x04" "\x14\0\0\0\0\0\0\0\x21\0" "\x83\x16\xdc\x8c" "\1\0\0\0\1\0\0\0" "\1\0\0\0" "ax"
    "PK\x03\x04" "\x14\0\0\x08\0\0\0\0\x21\0" "\0\0\0\0" "\0\0\0\0\0\0\0\0" "\3\0\0\0" "中"
    "PK\x01\x02" "\x14\0\x14\0\0\0\0\0\0\0\x21\0" "\x83\x16\xdc\x8c" "\1\0\0\0\1\0\0\0"
    "\1\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0" "a"
    "PK\x01\x02" "\x14\0\x14\0\0\x08\0\0\0\0\x21\0" "\0\0\0\0" "\0\0\0\0\0\0\0\0"
    "\3\0\0\0\0\0\0\0\0\0\0\0\0\0\x20\0\0\0" "中"
    "PK\x05\x06" "\0\0\0\0\2\0\2\0" "\x60\0\0\0\x41\0\0\0\0\0";

static void metadata_dword(unsigned char *p, unsigned value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

/* A single PE section with CLI, metadata streams and a version resource. */
static void metadata_image(unsigned char bytes[1536], int plus) {
    unsigned char *optional = bytes + 0x98, *dirs = optional + (plus ? 112 : 96);
    unsigned char *section = dirs + 128, *cli = bytes + 512, *root = bytes + 592;
    unsigned char *tables = root + 96, *resource = bytes + 1024, *version = resource + 88;
    memset(bytes, 0, 1536);
    memcpy(bytes, "MZ", 2); bytes[60] = 0x80;
    memcpy(bytes + 0x80, "PE\0\0", 4);
    metadata_dword(bytes + 0x84, plus ? 0x18664u : 0x1014cu);
    bytes[0x94] = (unsigned char)(plus ? 240 : 224);
    optional[0] = 0x0b; optional[1] = (unsigned char)(plus ? 2 : 1);
    metadata_dword(dirs - 4, 16);
    metadata_dword(dirs + 16, 0x2200); metadata_dword(dirs + 20, 180);
    metadata_dword(dirs + 112, 0x2000); metadata_dword(dirs + 116, 72);
    memcpy(section, ".text", 5);
    metadata_dword(section + 8, 1024); metadata_dword(section + 12, 0x2000);
    metadata_dword(section + 16, 1024); metadata_dword(section + 20, 512);
    cli[0] = 72; cli[4] = 2; cli[6] = 5;
    metadata_dword(cli + 8, 0x2050); metadata_dword(cli + 12, 212); cli[16] = 1;
    memcpy(root, "BSJB\1\0\1\0", 8);
    root[12] = 12;
    memcpy(root + 16, "v4.0.30319", 10);
    root[30] = 4;
    root[32] = 96; root[36] = 64; memcpy(root + 40, "#~", 2);
    root[44] = 160; root[48] = 25; memcpy(root + 52, "#Strings", 8);
    root[64] = 192; root[68] = 16; memcpy(root + 72, "#GUID", 5);
    root[80] = 208; root[84] = 4; memcpy(root + 88, "#Blob", 5);
    tables[4] = 2; tables[7] = 1;
    tables[8] = 1; tables[12] = 1;
    tables[24] = 1; tables[28] = 1;
    tables[34] = 14; tables[36] = 1;
    tables[42] = 4; tables[43] = 0x80;
    tables[46] = 1; tables[48] = 2; tables[50] = 3; tables[52] = 4;
    tables[60] = 1; tables[62] = 8;
    memcpy(root + 160, "\0Widget\0en-US\0Widget.dll", 25);
    resource[14] = 1; resource[16] = 16; metadata_dword(resource + 20, 0x80000018u);
    resource[38] = 1; resource[40] = 1; metadata_dword(resource + 44, 0x80000030u);
    resource[62] = 1; resource[68] = 72;
    metadata_dword(resource + 72, 0x2258); resource[76] = 92;
    version[0] = 92; version[2] = 52;
    memcpy(version + 6, "V\0S\0_\0V\0E\0R\0S\0I\0O\0N\0_\0I\0N\0F\0O", 29);
    metadata_dword(version + 40, 0xfeef04bdu);
    version[50] = 5; version[48] = 6; version[54] = 7; version[52] = 8;
    version[58] = 9; version[56] = 10; version[62] = 11; version[60] = 12;
    if (plus) {
        unsigned char *info = version + 92, *table = info + 36;
        unsigned char *file = table + 24, *product = file + 44;
        metadata_dword(dirs + 20, 340); resource[76] = 252; version[0] = 252;
        info[0] = 160; info[4] = 1;
        memcpy(info + 6, "S\0t\0r\0i\0n\0g\0F\0i\0l\0e\0I\0n\0f\0o", 27);
        table[0] = 124; table[4] = 1;
        memcpy(table + 6, "0\0" "4\0" "0\0" "9\0" "0\0" "4\0" "b\0" "0", 15);
        file[0] = 44; file[2] = 6; file[4] = 1;
        memcpy(file + 6, "F\0i\0l\0e\0V\0e\0r\0s\0i\0o\0n", 21);
        memcpy(file + 32, "5\0.\0" "3\0.\0" "0", 9);
        product[0] = 56; product[2] = 10; product[4] = 1;
        memcpy(product + 6, "P\0r\0o\0d\0u\0c\0t\0V\0e\0r\0s\0i\0o\0n", 27);
        memcpy(product + 36, "5\0.\0" "3\0.\0" "0\0+\0a\0b\0c", 17);
    }
}

static void metadata_cases(wire_client *client, int pilot) {
    line_fixture *fixture = (line_fixture *)calloc(1, sizeof(*fixture));
    unsigned char bytes[1536];
    cdx_json data = {0};
    int ok, entries, first, crc;
    const char *managed = ",\"format\":\"assembly\"";
    if (!fixture || !create_line_fixture(fixture, 6300, metadata_zip, sizeof(metadata_zip) - 1)) {
        record("MCP metadata fixture created", 0);
        if (fixture) remove_line_fixture(fixture);
        free(fixture); return;
    }
    ok = call_file_tool(client, "read_metadata", fixture, ",\"format\":\"zip\",\"limit\":1", 6301, &data);
    entries = ok ? cdx_json_get(&data, 0, "entries") : -1;
    first = entries >= 0 ? data.nodes[entries].first : -1;
    crc = cdx_json_get(&data, first, "crc32");
    record("MCP ZIP directory lists a bounded page with CRC", ok && string_is(&data, 0, "status", "ok") &&
        number_is(&data, "next_offset", 1) && number_is(&data, "total", 2) && number_is(&data, "returned", 1) &&
        string_is(&data, first, "name", "a") && crc >= 0 && data.nodes[crc].number == (double)0x8cdc1683u);
    cdx_json_free(&data);
    if (!pilot) {
        ok = call_file_tool(client, "read_metadata", fixture, ",\"format\":\"zip\",\"offset\":1", 6302, &data);
        entries = ok ? cdx_json_get(&data, 0, "entries") : -1;
        first = entries >= 0 ? data.nodes[entries].first : -1;
        record("MCP ZIP directory preserves UTF-8 names", ok && string_is(&data, first, "name", "中") &&
            number_is(&data, "returned", 1));
        cdx_json_free(&data);
        ok = write_line_fixture(fixture, metadata_zip, sizeof(metadata_zip) - 2, 0) &&
            call_file_tool(client, "read_metadata", fixture, ",\"format\":\"zip\"", 6303, &data);
        record("MCP truncated ZIP has no partial directory", ok && string_is(&data, 0, "status", "invalid_zip") &&
            cdx_json_get(&data, 0, "entries") < 0);
        cdx_json_free(&data);
        metadata_image(bytes, 0);
        ok = write_line_fixture(fixture, bytes, sizeof(bytes), 0) &&
            call_file_tool(client, "read_metadata", fixture, managed, 6304, &data);
        record("MCP PE32 CLI manifest and fixed versions", ok && string_is(&data, 0, "status", "ok") &&
            string_is(&data, 0, "name", "Widget") && string_is(&data, 0, "culture", "en-US") &&
            string_is(&data, 0, "version", "1.2.3.4") && string_is(&data, 0, "file_version", "5.6.7.8") &&
            string_is(&data, 0, "product_version", "9.10.11.12"));
        cdx_json_free(&data);
        metadata_image(bytes, 1);
        ok = write_line_fixture(fixture, bytes, sizeof(bytes), 0) &&
            call_file_tool(client, "read_metadata", fixture, managed, 6305, &data);
        record("MCP PE32+ keeps product build metadata", ok && string_is(&data, 0, "name", "Widget") &&
            string_is(&data, 0, "file_version", "5.3.0") && string_is(&data, 0, "product_version", "5.3.0+abc"));
        cdx_json_free(&data);
        bytes[592 + 96 + 60] = 255;
        ok = write_line_fixture(fixture, bytes, sizeof(bytes), 0) &&
            call_file_tool(client, "read_metadata", fixture, managed, 6306, &data);
        record("MCP invalid assembly string index", ok && string_is(&data, 0, "status", "invalid_metadata"));
        cdx_json_free(&data);
        memset(bytes + 0x98 + 112 + 112, 0, 8);
        ok = write_line_fixture(fixture, bytes, sizeof(bytes), 0) &&
            call_file_tool(client, "read_metadata", fixture, managed, 6307, &data);
        record("MCP native PE is not a managed assembly", ok && string_is(&data, 0, "status", "not_managed"));
        cdx_json_free(&data);
    }
    remove_line_fixture(fixture);
    free(fixture);
}
