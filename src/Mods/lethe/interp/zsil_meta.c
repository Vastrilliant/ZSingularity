#include "zsil_meta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    ZC_U1,
    ZC_U2,
    ZC_U4,
    ZC_STR,
    ZC_GUID,
    ZC_BLOB,
    ZC_IDX,
    ZC_CODED,
};

enum {
    ZCODED_RESOLUTIONSCOPE,
    ZCODED_TYPEDEFORREF,
    ZCODED_HASCONSTANT,
    ZCODED_HASCUSTOMATTRIBUTE,
    ZCODED_HASFIELDMARSHAL,
    ZCODED_HASDECLSECURITY,
    ZCODED_HASSEMANTICS,
    ZCODED_METHODDEFORREF,
    ZCODED_MEMBERFORWARDED,
    ZCODED_IMPLEMENTATION,
    ZCODED_CUSTOMATTRIBUTETYPE,
    ZCODED_TYPEORMETHODDEF,
    ZCODED_MEMBERREFPARENT,
};

typedef struct {
    uint8_t kind;
    uint16_t table;
    uint8_t coded;
} ZsilSchemaCol;

#define U1 { ZC_U1, 0, 0 }
#define U2 { ZC_U2, 0, 0 }
#define U4 { ZC_U4, 0, 0 }
#define STR { ZC_STR, 0, 0 }
#define GUID { ZC_GUID, 0, 0 }
#define BLOB { ZC_BLOB, 0, 0 }
#define IDX(t) { ZC_IDX, (t), 0 }
#define CODED(c) { ZC_CODED, 0, (c) }

typedef struct {
    const ZsilSchemaCol *cols;
    uint8_t count;
} ZsilSchema;

static const ZsilSchemaCol kSchemaModule[] = { U2, STR, GUID, GUID, GUID };
static const ZsilSchemaCol kSchemaTypeRef[] = { CODED(ZCODED_RESOLUTIONSCOPE), STR, STR };
static const ZsilSchemaCol kSchemaTypeDef[] = { U4, STR, STR, CODED(ZCODED_TYPEDEFORREF), IDX(ZSIL_T_FIELD), IDX(ZSIL_T_METHODDEF) };
static const ZsilSchemaCol kSchemaFieldPtr[] = { IDX(ZSIL_T_FIELD) };
static const ZsilSchemaCol kSchemaField[] = { U2, STR, BLOB };
static const ZsilSchemaCol kSchemaMethodPtr[] = { IDX(ZSIL_T_METHODDEF) };
static const ZsilSchemaCol kSchemaMethodDef[] = { U4, U2, U2, STR, BLOB, IDX(ZSIL_T_PARAM) };
static const ZsilSchemaCol kSchemaParamPtr[] = { IDX(ZSIL_T_PARAM) };
static const ZsilSchemaCol kSchemaParam[] = { U2, U2, STR };
static const ZsilSchemaCol kSchemaInterfaceImpl[] = { IDX(ZSIL_T_TYPEDEF), CODED(ZCODED_TYPEDEFORREF) };
static const ZsilSchemaCol kSchemaMemberRef[] = { CODED(ZCODED_MEMBERREFPARENT), STR, BLOB };
static const ZsilSchemaCol kSchemaConstant[] = { U2, CODED(ZCODED_HASCONSTANT), BLOB };
static const ZsilSchemaCol kSchemaCustomAttribute[] = { CODED(ZCODED_HASCUSTOMATTRIBUTE), CODED(ZCODED_CUSTOMATTRIBUTETYPE), BLOB };
static const ZsilSchemaCol kSchemaFieldMarshal[] = { CODED(ZCODED_HASFIELDMARSHAL), BLOB };
static const ZsilSchemaCol kSchemaDeclSecurity[] = { U2, CODED(ZCODED_HASDECLSECURITY), BLOB };
static const ZsilSchemaCol kSchemaClassLayout[] = { U2, U4, IDX(ZSIL_T_TYPEDEF) };
static const ZsilSchemaCol kSchemaFieldLayout[] = { U4, IDX(ZSIL_T_FIELD) };
static const ZsilSchemaCol kSchemaStandAloneSig[] = { BLOB };
static const ZsilSchemaCol kSchemaEventMap[] = { IDX(ZSIL_T_TYPEDEF), IDX(ZSIL_T_EVENT) };
static const ZsilSchemaCol kSchemaEventPtr[] = { IDX(ZSIL_T_EVENT) };
static const ZsilSchemaCol kSchemaEvent[] = { U2, STR, CODED(ZCODED_TYPEDEFORREF) };
static const ZsilSchemaCol kSchemaPropertyMap[] = { IDX(ZSIL_T_TYPEDEF), IDX(ZSIL_T_PROPERTY) };
static const ZsilSchemaCol kSchemaPropertyPtr[] = { IDX(ZSIL_T_PROPERTY) };
static const ZsilSchemaCol kSchemaProperty[] = { U2, STR, BLOB };
static const ZsilSchemaCol kSchemaMethodSemantics[] = { U2, IDX(ZSIL_T_METHODDEF), CODED(ZCODED_HASSEMANTICS) };
static const ZsilSchemaCol kSchemaMethodImpl[] = { IDX(ZSIL_T_TYPEDEF), CODED(ZCODED_METHODDEFORREF), CODED(ZCODED_METHODDEFORREF) };
static const ZsilSchemaCol kSchemaModuleRef[] = { STR };
static const ZsilSchemaCol kSchemaTypeSpec[] = { BLOB };
static const ZsilSchemaCol kSchemaImplMap[] = { U2, CODED(ZCODED_MEMBERFORWARDED), STR, IDX(ZSIL_T_MODULEREF) };
static const ZsilSchemaCol kSchemaFieldRva[] = { U4, IDX(ZSIL_T_FIELD) };
static const ZsilSchemaCol kSchemaEncLog[] = { U4, U4 };
static const ZsilSchemaCol kSchemaEncMap[] = { U4 };
static const ZsilSchemaCol kSchemaAssembly[] = { U4, U2, U2, U2, U2, U4, BLOB, STR, STR };
static const ZsilSchemaCol kSchemaAssemblyProcessor[] = { U4 };
static const ZsilSchemaCol kSchemaAssemblyOs[] = { U4, U4, U4 };
static const ZsilSchemaCol kSchemaAssemblyRef[] = { U2, U2, U2, U2, U4, BLOB, STR, STR, BLOB };
static const ZsilSchemaCol kSchemaAssemblyRefProcessor[] = { U4, IDX(ZSIL_T_ASSEMBLYREF) };
static const ZsilSchemaCol kSchemaAssemblyRefOs[] = { U4, U4, U4, IDX(ZSIL_T_ASSEMBLYREF) };
static const ZsilSchemaCol kSchemaFile[] = { U4, STR, BLOB };
static const ZsilSchemaCol kSchemaExportedType[] = { U4, U4, STR, STR, CODED(ZCODED_IMPLEMENTATION) };
static const ZsilSchemaCol kSchemaManifestResource[] = { U4, U4, STR, CODED(ZCODED_IMPLEMENTATION) };
static const ZsilSchemaCol kSchemaNestedClass[] = { IDX(ZSIL_T_TYPEDEF), IDX(ZSIL_T_TYPEDEF) };
static const ZsilSchemaCol kSchemaGenericParam[] = { U2, U2, CODED(ZCODED_TYPEORMETHODDEF), STR };
static const ZsilSchemaCol kSchemaMethodSpec[] = { CODED(ZCODED_METHODDEFORREF), BLOB };
static const ZsilSchemaCol kSchemaGenericParamConstraint[] = { IDX(ZSIL_T_GENERICPARAM), CODED(ZCODED_TYPEDEFORREF) };

#define SCHEMA(x) { x, (uint8_t)(sizeof(x) / sizeof((x)[0])) }

static const ZsilSchema kSchemas[ZSIL_T_COUNT] = {
    SCHEMA(kSchemaModule),
    SCHEMA(kSchemaTypeRef),
    SCHEMA(kSchemaTypeDef),
    SCHEMA(kSchemaFieldPtr),
    SCHEMA(kSchemaField),
    SCHEMA(kSchemaMethodPtr),
    SCHEMA(kSchemaMethodDef),
    SCHEMA(kSchemaParamPtr),
    SCHEMA(kSchemaParam),
    SCHEMA(kSchemaInterfaceImpl),
    SCHEMA(kSchemaMemberRef),
    SCHEMA(kSchemaConstant),
    SCHEMA(kSchemaCustomAttribute),
    SCHEMA(kSchemaFieldMarshal),
    SCHEMA(kSchemaDeclSecurity),
    SCHEMA(kSchemaClassLayout),
    SCHEMA(kSchemaFieldLayout),
    SCHEMA(kSchemaStandAloneSig),
    SCHEMA(kSchemaEventMap),
    SCHEMA(kSchemaEventPtr),
    SCHEMA(kSchemaEvent),
    SCHEMA(kSchemaPropertyMap),
    SCHEMA(kSchemaPropertyPtr),
    SCHEMA(kSchemaProperty),
    SCHEMA(kSchemaMethodSemantics),
    SCHEMA(kSchemaMethodImpl),
    SCHEMA(kSchemaModuleRef),
    SCHEMA(kSchemaTypeSpec),
    SCHEMA(kSchemaImplMap),
    SCHEMA(kSchemaFieldRva),
    SCHEMA(kSchemaEncLog),
    SCHEMA(kSchemaEncMap),
    SCHEMA(kSchemaAssembly),
    SCHEMA(kSchemaAssemblyProcessor),
    SCHEMA(kSchemaAssemblyOs),
    SCHEMA(kSchemaAssemblyRef),
    SCHEMA(kSchemaAssemblyRefProcessor),
    SCHEMA(kSchemaAssemblyRefOs),
    SCHEMA(kSchemaFile),
    SCHEMA(kSchemaExportedType),
    SCHEMA(kSchemaManifestResource),
    SCHEMA(kSchemaNestedClass),
    SCHEMA(kSchemaGenericParam),
    SCHEMA(kSchemaMethodSpec),
    SCHEMA(kSchemaGenericParamConstraint),
};

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const uint8_t kResolutionScopeTables[] = { 0x00, 0x1A, 0x23, 0x01, 0xFE };
static const uint8_t kTypeDefOrRefTables[] = { 0x02, 0x01, 0x1B, 0xFE };
static const uint8_t kHasConstantTables[] = { 0x04, 0x08, 0x17, 0xFE };
static const uint8_t kHasCustomAttributeTables[] = { 0x06, 0x04, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x00, 0x0E, 0x17, 0x14, 0x11, 0x1A, 0x1B, 0x20, 0x23, 0x26, 0x27, 0x28, 0x2A, 0x2C, 0x2B, 0xFE };
static const uint8_t kHasFieldMarshalTables[] = { 0x04, 0x08, 0xFE };
static const uint8_t kHasDeclSecurityTables[] = { 0x02, 0x06, 0x20, 0xFE };
static const uint8_t kHasSemanticsTables[] = { 0x14, 0x17, 0xFE };
static const uint8_t kMethodDefOrRefTables[] = { 0x06, 0x0A, 0xFE };
static const uint8_t kMemberForwardedTables[] = { 0x04, 0x06, 0xFE };
static const uint8_t kImplementationTables[] = { 0x26, 0x23, 0x27, 0xFE };
static const uint8_t kCustomAttributeTypeTables[] = { 0xFF, 0xFF, 0x06, 0x0A, 0xFF, 0xFF, 0xFE };
static const uint8_t kTypeOrMethodDefTables[] = { 0x02, 0x06, 0xFE };
static const uint8_t kMemberRefParentTables[] = { 0x02, 0x01, 0x1A, 0x06, 0x1B, 0xFE };

static const uint8_t *coded_tables(uint8_t coded, uint8_t *tagBits) {
    switch (coded) {
        case ZCODED_RESOLUTIONSCOPE: *tagBits = 2; return kResolutionScopeTables;
        case ZCODED_TYPEDEFORREF: *tagBits = 2; return kTypeDefOrRefTables;
        case ZCODED_HASCONSTANT: *tagBits = 2; return kHasConstantTables;
        case ZCODED_HASCUSTOMATTRIBUTE: *tagBits = 5; return kHasCustomAttributeTables;
        case ZCODED_HASFIELDMARSHAL: *tagBits = 1; return kHasFieldMarshalTables;
        case ZCODED_HASDECLSECURITY: *tagBits = 2; return kHasDeclSecurityTables;
        case ZCODED_HASSEMANTICS: *tagBits = 1; return kHasSemanticsTables;
        case ZCODED_METHODDEFORREF: *tagBits = 1; return kMethodDefOrRefTables;
        case ZCODED_MEMBERFORWARDED: *tagBits = 1; return kMemberForwardedTables;
        case ZCODED_IMPLEMENTATION: *tagBits = 2; return kImplementationTables;
        case ZCODED_CUSTOMATTRIBUTETYPE: *tagBits = 3; return kCustomAttributeTypeTables;
        case ZCODED_TYPEORMETHODDEF: *tagBits = 1; return kTypeOrMethodDefTables;
        case ZCODED_MEMBERREFPARENT: *tagBits = 3; return kMemberRefParentTables;
        default: *tagBits = 0; return NULL;
    }
}

uint32_t zsil_meta_coded_decode(uint32_t value, uint8_t tagBits, uint16_t *outTable, uint32_t *outRid) {
    uint32_t tag = value & ((1u << tagBits) - 1u);
    if (outRid) *outRid = value >> tagBits;
    if (outTable) *outTable = (uint16_t)tag;
    return tag;
}

uint32_t zsil_meta_rows(const ZsilMeta *meta, uint16_t table) {
    if (!meta || table >= 64) return 0;
    return meta->tables[table].rows;
}

uint32_t zsil_meta_token_rid(uint32_t token) {
    return token & 0x00FFFFFFu;
}

uint16_t zsil_meta_token_table(uint32_t token) {
    return (uint16_t)(token >> 24);
}

bool zsil_meta_token_valid(const ZsilMeta *meta, uint32_t token) {
    uint16_t table = zsil_meta_token_table(token);
    uint32_t rid = zsil_meta_token_rid(token);
    return table < ZSIL_T_COUNT && rid >= 1 && rid <= zsil_meta_rows(meta, table);
}

const uint8_t *zsil_meta_row(const ZsilMeta *meta, uint16_t table, uint32_t rid) {
    if (!meta || table >= ZSIL_T_COUNT || rid == 0 || rid > meta->tables[table].rows) return NULL;
    return meta->tables[table].data + (size_t)(rid - 1) * meta->tables[table].rowSize;
}

uint8_t zsil_row_u8(const uint8_t *row, uint16_t offset) {
    return row[offset];
}

uint16_t zsil_row_u16(const uint8_t *row, uint16_t offset) {
    return rd16(row + offset);
}

uint32_t zsil_row_u32(const uint8_t *row, uint16_t offset) {
    return rd32(row + offset);
}

const uint8_t *zsil_meta_col(const ZsilMeta *meta, uint16_t table, uint32_t rid, uint8_t col, uint8_t *outWidth) {
    const uint8_t *row = zsil_meta_row(meta, table, rid);
    if (!row || col >= meta->tables[table].colCount) return NULL;
    uint16_t off = meta->tables[table].colOffset[col];
    uint8_t width = (uint8_t)(meta->tables[table].colOffset[col + 1] - off);
    if (outWidth) *outWidth = width;
    return row + off;
}

uint32_t zsil_meta_col_u32(const ZsilMeta *meta, uint16_t table, uint32_t rid, uint8_t col) {
    const uint8_t *p = zsil_meta_col(meta, table, rid, col, NULL);
    if (!p) return 0;
    uint8_t width = 0;
    zsil_meta_col(meta, table, rid, col, &width);
    switch (width) {
        case 1: return p[0];
        case 2: return rd16(p);
        case 4: return rd32(p);
        default: return 0;
    }
}

const char *zsil_meta_string(const ZsilMeta *meta, uint32_t index) {
    if (!meta || !meta->strings || index >= meta->stringsSize) return "";
    return (const char *)(meta->strings + index);
}

ZsilBlob zsil_meta_blob(const ZsilMeta *meta, uint32_t index) {
    ZsilBlob out = { NULL, 0 };
    if (!meta || !meta->blob || index >= meta->blobSize) return out;
    const uint8_t *p = meta->blob + index;
    const uint8_t *end = meta->blob + meta->blobSize;
    uint32_t len = 0;
    if (p >= end) return out;
    if ((*p & 0x80) == 0) {
        len = *p++;
    } else if ((*p & 0xC0) == 0x80) {
        if (p + 1 >= end) return out;
        len = ((uint32_t)(p[0] & 0x3F) << 8) | p[1];
        p += 2;
    } else if ((*p & 0xE0) == 0xC0) {
        if (p + 3 >= end) return out;
        len = ((uint32_t)(p[0] & 0x1F) << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        p += 4;
    } else {
        return out;
    }
    if ((size_t)(end - p) < len) return out;
    out.data = p;
    out.size = len;
    return out;
}

ZsilBlob zsil_meta_user_string(const ZsilMeta *meta, uint32_t token) {
    ZsilBlob out = { NULL, 0 };
    uint32_t index = token & 0x00FFFFFFu;
    if (!meta || !meta->userStrings || index >= meta->userStringsSize) return out;
    const uint8_t *p = meta->userStrings + index;
    const uint8_t *end = meta->userStrings + meta->userStringsSize;
    uint32_t len = 0;
    if ((*p & 0x80) == 0) {
        len = *p++;
    } else if ((*p & 0xC0) == 0x80) {
        if (p + 1 >= end) return out;
        len = ((uint32_t)(p[0] & 0x3F) << 8) | p[1];
        p += 2;
    } else if ((*p & 0xE0) == 0xC0) {
        if (p + 3 >= end) return out;
        len = ((uint32_t)(p[0] & 0x1F) << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
        p += 4;
    } else {
        return out;
    }
    if (len == 0 || (size_t)(end - p) < len) return out;
    out.data = p;
    out.size = len - 1;
    return out;
}

bool zsil_rva_to_offset(const ZsilMeta *meta, uint32_t rva, uint32_t *outOffset) {
    if (!meta) return false;
    for (uint16_t i = 0; i < meta->sectionCount; i++) {
        uint32_t va = meta->sections[i].va;
        uint32_t span = meta->sections[i].vsize > meta->sections[i].rawSize ? meta->sections[i].vsize : meta->sections[i].rawSize;
        if (rva >= va && rva < va + span) {
            uint32_t delta = rva - va;
            if (delta >= meta->sections[i].rawSize) return false;
            uint32_t off = meta->sections[i].raw + delta;
            if (off >= meta->imageSize) return false;
            if (outOffset) *outOffset = off;
            return true;
        }
    }
    if (rva < meta->imageSize) {
        if (outOffset) *outOffset = rva;
        return true;
    }
    return false;
}

void zsil_sig_init(ZsilSig *sig, ZsilBlob blob) {
    sig->data = blob.data;
    sig->size = blob.size;
    sig->pos = 0;
    sig->error = blob.data == NULL;
}

uint8_t zsil_sig_u8(ZsilSig *sig) {
    if (!sig || sig->error || sig->pos >= sig->size) {
        if (sig) sig->error = true;
        return 0;
    }
    return sig->data[sig->pos++];
}

uint32_t zsil_sig_compressed(ZsilSig *sig) {
    if (!sig || sig->error || sig->pos >= sig->size) {
        if (sig) sig->error = true;
        return 0;
    }
    const uint8_t *p = sig->data + sig->pos;
    uint32_t remain = sig->size - sig->pos;
    uint8_t b = p[0];
    if ((b & 0x80) == 0) {
        sig->pos += 1;
        return b;
    }
    if ((b & 0xC0) == 0x80) {
        if (remain < 2) { sig->error = true; return 0; }
        sig->pos += 2;
        return ((uint32_t)(b & 0x3F) << 8) | p[1];
    }
    if ((b & 0xE0) == 0xC0) {
        if (remain < 4) { sig->error = true; return 0; }
        sig->pos += 4;
        return ((uint32_t)(b & 0x1F) << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    }
    sig->error = true;
    return 0;
}

uint32_t zsil_sig_token(ZsilSig *sig) {
    uint32_t coded = zsil_sig_compressed(sig);
    if (!sig || sig->error) {
        if (sig) sig->error = true;
        return 0;
    }
    uint16_t table = ZSIL_T_TYPEDEF;
    if ((coded & 3) == 1) table = ZSIL_T_TYPEREF;
    else if ((coded & 3) == 2) table = ZSIL_T_TYPESPEC;
    return ((uint32_t)table << 24) | (coded >> 2);
}

ZsilBlob zsil_sig_blob(ZsilSig *sig) {
    ZsilBlob out = { NULL, 0 };
    uint32_t len = zsil_sig_compressed(sig);
    if (!sig || sig->error || sig->size - sig->pos < len) {
        if (sig) sig->error = true;
        return out;
    }
    out.data = sig->data + sig->pos;
    out.size = len;
    sig->pos += len;
    return out;
}

static ZsilStatus parse_metadata(ZsilMeta *meta) {
    if (meta->metadataSize < 20) return ZSIL_ERR_FORMAT;
    const uint8_t *md = meta->metadata;
    if (memcmp(md, "BSJB", 4) != 0) return ZSIL_ERR_FORMAT;
    uint32_t versionLen = rd32(md + 12);
    if (versionLen > meta->metadataSize || 16u + versionLen + 4u > meta->metadataSize) return ZSIL_ERR_FORMAT;
    const uint8_t *p = md + 16 + versionLen;
    uint16_t streamCount = rd16(p + 2);
    p += 4;
    const uint8_t *end = md + meta->metadataSize;
    for (uint16_t i = 0; i < streamCount; i++) {
        if ((size_t)(end - p) < 9) return ZSIL_ERR_FORMAT;
        uint32_t off = rd32(p);
        uint32_t size = rd32(p + 4);
        p += 8;
        const char *name = (const char *)p;
        size_t nameLen = strnlen(name, (size_t)(end - p));
        if (p + nameLen >= end) return ZSIL_ERR_FORMAT;
        size_t skip = (nameLen + 1 + 3) & ~(size_t)3;
        p += skip;
        if ((size_t)off + size > meta->metadataSize) return ZSIL_ERR_FORMAT;
        const uint8_t *data = md + off;
        if (strcmp(name, "#~") == 0 || strcmp(name, "#-") == 0) {
            meta->tablesData = data;
            meta->tablesSize = size;
        } else if (strcmp(name, "#Strings") == 0) {
            meta->strings = data;
            meta->stringsSize = size;
        } else if (strcmp(name, "#US") == 0) {
            meta->userStrings = data;
            meta->userStringsSize = size;
        } else if (strcmp(name, "#Blob") == 0) {
            meta->blob = data;
            meta->blobSize = size;
        } else if (strcmp(name, "#GUID") == 0) {
            meta->guid = data;
            meta->guidSize = size;
        }
    }
    if (!meta->tablesData || meta->tablesSize < 24) return ZSIL_ERR_FORMAT;
    const uint8_t *t = meta->tablesData;
    meta->heapSizes = t[6];
    meta->validMaskLow = rd32(t + 8);
    meta->validMaskHigh = rd32(t + 12);
    const uint8_t *q = t + 24;
    const uint8_t *tend = t + meta->tablesSize;
    for (uint16_t table = 0; table < 64; table++) {
        bool present = table < 32 ? ((meta->validMaskLow >> table) & 1u) != 0 : ((meta->validMaskHigh >> (table - 32)) & 1u) != 0;
        if (!present) continue;
        if ((size_t)(tend - q) < 4) return ZSIL_ERR_FORMAT;
        meta->tables[table].rows = rd32(q);
        q += 4;
    }
    if ((meta->heapSizes & 0x40) != 0) {
        if ((size_t)(tend - q) < 4) return ZSIL_ERR_FORMAT;
        q += 4;
    }
    for (uint16_t table = 0; table < ZSIL_T_COUNT; table++) {
        if (meta->tables[table].rows == 0) continue;
        const ZsilSchema *schema = &kSchemas[table];
        uint32_t offset = 0;
        meta->tables[table].colCount = schema->count;
        for (uint8_t c = 0; c < schema->count; c++) {
            const ZsilSchemaCol *sc = &schema->cols[c];
            meta->tables[table].colOffset[c] = (uint16_t)offset;
            uint32_t width = 2;
            switch (sc->kind) {
                case ZC_U1: width = 1; break;
                case ZC_U2: width = 2; break;
                case ZC_U4: width = 4; break;
                case ZC_STR: width = (meta->heapSizes & 0x01) ? 4 : 2; break;
                case ZC_GUID: width = (meta->heapSizes & 0x02) ? 4 : 2; break;
                case ZC_BLOB: width = (meta->heapSizes & 0x04) ? 4 : 2; break;
                case ZC_IDX: width = meta->tables[sc->table].rows < 0x10000 ? 2 : 4; break;
                case ZC_CODED: {
                    uint8_t bits = 0;
                    const uint8_t *map = coded_tables(sc->coded, &bits);
                    uint32_t maxRows = 0;
                    for (const uint8_t *m = map; m && *m != 0xFE; m++) {
                        if (*m < 64 && meta->tables[*m].rows > maxRows) maxRows = meta->tables[*m].rows;
                    }
                    width = maxRows < (1u << (16 - bits)) ? 2 : 4;
                    break;
                }
                default: break;
            }
            offset += width;
        }
        meta->tables[table].rowSize = offset;
        meta->tables[table].colOffset[schema->count] = (uint16_t)offset;
        uint64_t bytes = (uint64_t)offset * meta->tables[table].rows;
        if (bytes > (uint64_t)(tend - q)) return ZSIL_ERR_FORMAT;
        meta->tables[table].data = (uint8_t *)q;
        q += bytes;
    }
    return ZSIL_OK;
}

ZsilStatus zsil_meta_load_memory(const uint8_t *data, size_t size, bool copy, ZsilMeta *outMeta) {
    if (!data || !outMeta || size < 0x40) return ZSIL_ERR_ARG;
    memset(outMeta, 0, sizeof(*outMeta));
    if (copy) {
        uint8_t *buf = (uint8_t *)malloc(size);
        if (!buf) return ZSIL_ERR_MEMORY;
        memcpy(buf, data, size);
        outMeta->image = buf;
        outMeta->ownsImage = true;
    } else {
        outMeta->image = (uint8_t *)data;
        outMeta->ownsImage = false;
    }
    outMeta->imageSize = size;
    const uint8_t *img = outMeta->image;
    if (img[0] != 'M' || img[1] != 'Z') goto bad;
    uint32_t peOff = rd32(img + 0x3C);
    if (peOff + 24 > size || memcmp(img + peOff, "PE\0\0", 4) != 0) goto bad;
    uint16_t sectionCount = rd16(img + peOff + 6);
    uint16_t optSize = rd16(img + peOff + 20);
    if (sectionCount > 24) goto bad;
    uint32_t optOff = peOff + 24;
    if (optOff + optSize > size || optSize < 96) goto bad;
    uint16_t magic = rd16(img + optOff);
    uint32_t dirOff;
    if (magic == 0x10B) {
        dirOff = optOff + 96;
    } else if (magic == 0x20B) {
        dirOff = optOff + 112;
        if (optSize < 112) goto bad;
    } else {
        goto bad;
    }
    if (dirOff + 15 * 8 + 8 > optOff + optSize) goto bad;
    uint32_t cliRva = rd32(img + dirOff + 14 * 8);
    if (cliRva == 0) goto bad;
    uint32_t secOff = optOff + optSize;
    if (secOff + (uint32_t)sectionCount * 40 > size) goto bad;
    outMeta->sectionCount = sectionCount;
    for (uint16_t i = 0; i < sectionCount; i++) {
        const uint8_t *s = img + secOff + (uint32_t)i * 40;
        outMeta->sections[i].vsize = rd32(s + 8);
        outMeta->sections[i].va = rd32(s + 12);
        outMeta->sections[i].rawSize = rd32(s + 16);
        outMeta->sections[i].raw = rd32(s + 20);
        if ((uint64_t)outMeta->sections[i].raw + outMeta->sections[i].rawSize > size) goto bad;
    }
    uint32_t cliOff = 0;
    if (!zsil_rva_to_offset(outMeta, cliRva, &cliOff) || cliOff + 72 > size) goto bad;
    if (rd32(img + cliOff) < 72) goto bad;
    uint32_t mdRva = rd32(img + cliOff + 8);
    uint32_t mdSize = rd32(img + cliOff + 12);
    outMeta->cliFlags = rd32(img + cliOff + 16);
    outMeta->entryPointToken = rd32(img + cliOff + 20);
    uint32_t mdOff = 0;
    if (!zsil_rva_to_offset(outMeta, mdRva, &mdOff) || (uint64_t)mdOff + mdSize > size) goto bad;
    outMeta->metadata = img + mdOff;
    outMeta->metadataSize = mdSize;
    if (parse_metadata(outMeta) != ZSIL_OK) goto bad;
    return ZSIL_OK;
bad:
    zsil_meta_free(outMeta);
    return ZSIL_ERR_FORMAT;
}

ZsilStatus zsil_meta_load_file(const char *path, ZsilMeta *outMeta) {
    if (!path || !outMeta) return ZSIL_ERR_ARG;
    FILE *f = fopen(path, "rb");
    if (!f) return ZSIL_ERR_IO;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return ZSIL_ERR_IO;
    }
    long len = ftell(f);
    if (len <= 0 || len > 128 * 1024 * 1024) {
        fclose(f);
        return ZSIL_ERR_IO;
    }
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)len);
    if (!buf) {
        fclose(f);
        return ZSIL_ERR_MEMORY;
    }
    if (fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return ZSIL_ERR_IO;
    }
    fclose(f);
    ZsilStatus status = zsil_meta_load_memory(buf, (size_t)len, false, outMeta);
    if (status != ZSIL_OK) {
        free(buf);
        return status;
    }
    outMeta->ownsImage = true;
    return ZSIL_OK;
}

void zsil_meta_free(ZsilMeta *meta) {
    if (!meta) return;
    if (meta->ownsImage && meta->image) free(meta->image);
    memset(meta, 0, sizeof(*meta));
}
