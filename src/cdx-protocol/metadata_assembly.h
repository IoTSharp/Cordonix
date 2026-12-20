/* Private PE/CLI reader for metadata.c. All offsets refer to checked on-disk spans. */
typedef struct pe_image {
    span file, sections, directories;
    metadata_request *request;
} pe_image;

static span pe_region(const pe_image *image, uint32_t address, uint32_t size) {
    size_t i;
    span none = {0};
    if (!address || !size) return none;
    for (i = 0; i < image->sections.n && !stopped(image->request); i += 40) {
        const unsigned char *section = image->sections.p + i;
        uint32_t base = u32(section + 12), raw_size = u32(section + 16), start = u32(section + 20);
        if (address >= base && address - base < raw_size) {
            if (!fits(image->file, start, raw_size) || size > raw_size - (address - base)) return none;
            return slice(image->file, start + (address - base), size);
        }
    }
    return none;
}

static const char *cli_metadata(pe_image *image, span *root) {
    span file = image->file, optional, cli;
    const unsigned char *coff, *directory;
    size_t offset, count, start;
    if (!fits(file, 0, 64) || u16(file.p) != 0x5a4d) return "invalid_pe";
    offset = u32(file.p + 60);
    if (offset < 64 || !fits(file, offset, 24) || u32(file.p + offset) != 0x4550) return "invalid_pe";
    coff = file.p + offset + 4;
    count = u16(coff + 2);
    optional = slice(file, offset + 24, u16(coff + 16));
    if (count < 1 || count > 96 || optional.n < 2) return "invalid_pe";
    if (u16(optional.p) == 0x10b) start = 96;
    else if (u16(optional.p) == 0x20b) start = 112;
    else return "invalid_pe";
    image->sections = slice(file, offset + 24 + optional.n, count * 40);
    if (!image->sections.p || optional.n < start) return "invalid_pe";
    count = u32(optional.p + start - 4);
    if (count > (optional.n - start) / 8) return "invalid_pe";
    if (count < 15) return "not_managed";
    image->directories = slice(optional, start, count * 8);
    directory = image->directories.p + 14 * 8;
    if (!u32(directory) && !u32(directory + 4)) return "not_managed";
    cli = pe_region(image, u32(directory), u32(directory + 4));
    if (cli.n < 72 || u32(cli.p) < 72 || u32(cli.p) > cli.n) return "invalid_pe";
    *root = pe_region(image, u32(cli.p + 8), u32(cli.p + 12));
    if (root->n < 20 || u32(root->p) != 0x424a5342) return "invalid_metadata";
    return NULL;
}

static int metadata_streams(span root, metadata_request *request, span *tables, span *strings) {
    size_t pos = 16, version = u32(root.p + 12), i, count;
    if (!version || !fits(root, pos, version) || (version & 3u)) return 0;
    pos += version;
    if (!fits(root, pos, 4)) return 0;
    count = u16(root.p + pos + 2);
    pos += 4;
    if (count > 32) return 0;
    for (i = 0; i < count && !stopped(request); ++i) {
        size_t offset, length, available;
        const char *name, *end;
        if (!fits(root, pos, 9)) return 0;
        offset = u32(root.p + pos); length = u32(root.p + pos + 4);
        if (!fits(root, offset, length)) return 0;
        pos += 8;
        available = root.n - pos;
        name = (const char *)root.p + pos;
        end = (const char *)memchr(name, 0, available > 32 ? 32 : available);
        if (!end || end == name) return 0;
        pos += ((size_t)(end - name) + 4u) & ~(size_t)3;
        if (!strcmp(name, "#~") || !strcmp(name, "#-")) {
            if (tables->p) return 0;
            *tables = slice(root, offset, length);
        } else if (!strcmp(name, "#Strings")) {
            if (strings->p) return 0;
            *strings = slice(root, offset, length);
        }
    }
    return i == count && pos <= root.n && tables->n >= 24 && strings->n && !*strings->p &&
        tables->p >= root.p + pos && strings->p >= root.p + pos &&
        (tables->p + tables->n <= strings->p || strings->p + strings->n <= tables->p);
}

/* ECMA-335 II.24.2.6. A coded index reserves low bits for a table tag. */
static unsigned coded(const uint32_t *rows, unsigned bits, const unsigned char *targets,
                      metadata_request *request) {
    unsigned i;
    for (i = 0; i < 23 && targets[i] != 255 && !stopped(request); ++i)
        if (rows[targets[i]] >= (65536u >> bits)) return 4;
    return 2;
}

static int heap_string(span strings, uint32_t index, const char **text) {
    const char *end;
    size_t available;
    if (index >= strings.n) return 0;
    available = strings.n - index;
    *text = (const char *)strings.p + index;
    end = (const char *)memchr(*text, 0, available < 4097 ? available : 4097);
    return end && cdx_validate_utf8(*text, (size_t)(end - *text));
}

static const char *assembly_row(span tables, span strings, metadata_request *request,
                                const char **name, const char **culture, const unsigned char **version) {
    static const unsigned char resolution[] = {0,26,35,1,255}, type[] = {2,1,27,255},
        member[] = {2,1,26,6,27,255}, constant[] = {4,8,23,255},
        attribute[] = {6,4,1,2,8,9,10,0,14,23,20,17,26,27,32,35,38,39,40,42,44,43,255},
        constructor[] = {6,10,255}, marshal[] = {4,8,255}, security[] = {2,6,32,255},
        semantics[] = {20,23,255}, method[] = {6,10,255}, forwarded[] = {4,6,255};
    uint32_t rows[64] = {0};
    size_t pos = 24, i;
    unsigned heap = tables.p[6], s = heap & 1u ? 4u : 2u, g = heap & 2u ? 4u : 2u, b = heap & 4u ? 4u : 2u;
    const unsigned char *row, *indices;
    for (i = 0; i < 64 && !stopped(request); ++i) {
        if (!(tables.p[8 + i / 8] & (1u << (i % 8)))) continue;
        if (!fits(tables, pos, 4)) return "invalid_metadata";
        rows[i] = u32(tables.p + pos);
        pos += 4;
    }
    if (request->stop) return request->stop;
    if (heap & 0x40u) pos += 4;
    if (!rows[32]) return "not_assembly";
    if (rows[32] != 1 || rows[0] != 1) return "invalid_metadata";
    {
        unsigned td = rows[2] < 65536 ? 2u : 4u, field = rows[4] < 65536 ? 2u : 4u;
        unsigned md = rows[6] < 65536 ? 2u : 4u, param = rows[8] < 65536 ? 2u : 4u;
        unsigned event = rows[20] < 65536 ? 2u : 4u, property = rows[23] < 65536 ? 2u : 4u;
        unsigned tr = coded(rows, 2, type, request);
        /* Row sizes in metadata table order, Module (0x00) through ENCMap (0x1f). */
        const unsigned widths[32] = {
            2+s+3*g, coded(rows,2,resolution,request)+2*s, 4+2*s+tr+field+md, field,
            2+s+b, md, 8+s+b+param, param,
            4+s, td+tr, coded(rows,3,member,request)+s+b, 2+coded(rows,2,constant,request)+b,
            coded(rows,5,attribute,request)+coded(rows,3,constructor,request)+b,
            coded(rows,1,marshal,request)+b, 2+coded(rows,2,security,request)+b, 6+td,
            4+field, b, td+event, event,
            2+s+tr, td+property, property, 2+s+b,
            2+md+coded(rows,1,semantics,request), td+2*coded(rows,1,method,request), s, b,
            2+coded(rows,1,forwarded,request)+s+(rows[26] < 65536 ? 2u : 4u), 4+field, 8, 4
        };
        for (i = 0; i < 32 && !stopped(request); ++i) {
            if (pos > tables.n || rows[i] > (tables.n - pos) / widths[i]) return "invalid_metadata";
            pos += (size_t)rows[i] * widths[i];
        }
    }
    if (request->stop) return request->stop;
    if (!fits(tables, pos, 16 + b + 2*s)) return "invalid_metadata";
    row = tables.p + pos;
    indices = row + 16 + b;
    if (!heap_string(strings, s == 2 ? u16(indices) : u32(indices), name) || !**name ||
        !heap_string(strings, s == 2 ? u16(indices+s) : u32(indices+s), culture)) return "invalid_metadata";
    *version = row + 4;
    return NULL;
}

static void version_number(cdx_json_output *out, const unsigned char *p, int fixed_info) {
    char text[32];
    if (!p) { cdx_json_raw(out, "null"); return; }
    (void)snprintf(text, sizeof(text), "%u.%u.%u.%u", u16(p + (fixed_info ? 2 : 0)),
        u16(p + (fixed_info ? 0 : 2)), u16(p + (fixed_info ? 6 : 4)), u16(p + (fixed_info ? 4 : 6)));
    cdx_json_quote(out, text, strlen(text));
}

/* Select the first RT_VERSION name/language leaf. Never invoke the OS image loader. */
static span version_resource(const pe_image *image) {
    const unsigned char *directory = image->directories.p + 16;
    span resources = pe_region(image, u32(directory), u32(directory + 4)), none = {0};
    size_t pos = 0, level;
    for (level = 0; level < 3 && !stopped(image->request); ++level) {
        unsigned count, i;
        uint32_t target;
        if (!fits(resources, pos, 16)) return none;
        count = u16(resources.p + pos + 12) + u16(resources.p + pos + 14);
        pos += 16;
        if (!count || count > 4096 || !fits(resources, pos, 8u*count)) return none;
        for (i = 0; i < count && !stopped(image->request); ++i, pos += 8)
            if (level || u32(resources.p + pos) == 16) break;
        if (i == count || image->request->stop) return none;
        target = u32(resources.p + pos + 4);
        if ((target >> 31) != (unsigned)(level < 2)) return none;
        pos = target & 0x7fffffffu;
    }
    if (level != 3 || !fits(resources, pos, 16)) return none;
    return pe_region(image, u32(resources.p + pos), u32(resources.p + pos + 4));
}

/* Each block has a UTF-16 key and a DWORD-aligned value. Only string values
   count UTF-16 code units. Container blocks have no value. */
static span version_child(span children, const char *key, int leaf, metadata_request *request) {
    span none = {0};
    size_t at = 0;
    unsigned i;
    for (i = 0; i < 128 && fits(children, at, 8) && !stopped(request); ++i) {
        const unsigned char *block = children.p + at;
        size_t size = u16(block), units = u16(block + 2), end, value;
        int match = 1;
        if (size < 8 || !fits(children, at, size)) return none;
        for (end = 6; end + 2 <= size && end < 134 && !stopped(request); end += 2) {
            unsigned ch = u16(block + end);
            if (key && match && ch != (unsigned char)key[(end - 6) / 2]) match = 0;
            if (!ch) break;
        }
        if (end + 2 > size || end >= 134 || request->stop) return none;
        if (match) {
            value = (end + 5u) & ~(size_t)3;
            if (value > size) return none;
            if (!leaf) return units ? none : slice(children, at + value, size - value);
            if (u16(block + 4) != 1 || units < 2 || units > 2049 || units * 2 > size - value ||
                u16(block + value + (units - 1) * 2)) return none;
            return slice(children, at + value, (units - 1) * 2);
        }
        at += (size + 3u) & ~(size_t)3;
    }
    return none;
}

static void version_value(cdx_json_output *out, span table, const char *key,
                          const unsigned char *fallback, metadata_request *request) {
    span field = version_child(table, key, 1, request);
    char *text = NULL;
    size_t length = 0;
    if (field.n && cdx_decode_to_utf8(field.p, field.n, CDX_ENCODING_UTF16LE, &text, &length) &&
        length && !memchr(text, 0, length)) cdx_json_quote(out, text, length);
    else version_number(out, fallback, 1);
    free(text);
}

static const char *assembly_metadata(span file, metadata_request *request, cdx_json_output *out) {
    pe_image image = {0};
    span root = {0}, tables = {0}, strings = {0}, resource, table = {0};
    const unsigned char *version = NULL, *fixed = NULL;
    const char *name = NULL, *culture = NULL, *error;
    static const unsigned char key[] = "V\0S\0_\0V\0E\0R\0S\0I\0O\0N\0_\0I\0N\0F\0O\0\0";
    image.file = file;
    image.request = request;
    error = cli_metadata(&image, &root);
    if (error) return error;
    if (!metadata_streams(root, request, &tables, &strings)) return "invalid_metadata";
    error = assembly_row(tables, strings, request, &name, &culture, &version);
    if (error) return error;
    resource = version_resource(&image);
    if (resource.n >= 92 && u16(resource.p) >= 92 && u16(resource.p) <= resource.n &&
        u16(resource.p + 2) == 52 && !memcmp(resource.p + 6, key, sizeof(key)) &&
        u32(resource.p + 40) == 0xfeef04bdu) {
        span children = slice(resource, 92, u16(resource.p) - 92);
        span info = version_child(children, "StringFileInfo", 0, request);
        fixed = resource.p + 40;
        table = version_child(info, NULL, 0, request);
    }
    cdx_json_raw(out, "{\"status\":\"ok\",\"format\":\"assembly\",\"name\":"); cdx_json_quote(out, name, strlen(name));
    cdx_json_raw(out, ",\"version\":"); version_number(out, version, 0);
    cdx_json_raw(out, ",\"culture\":"); cdx_json_quote(out, culture, strlen(culture));
    cdx_json_raw(out, ",\"file_version\":"); version_value(out, table, "FileVersion", fixed ? fixed + 8 : NULL, request);
    cdx_json_raw(out, ",\"product_version\":"); version_value(out, table, "ProductVersion", fixed ? fixed + 16 : NULL, request);
    cdx_json_raw(out, "}");
    return NULL;
}
