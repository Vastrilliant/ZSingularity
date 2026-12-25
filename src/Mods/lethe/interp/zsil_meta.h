#ifndef ZSIL_META_H
#define ZSIL_META_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    ZSIL_OK = 0,
    ZSIL_ERR_ARG,
    ZSIL_ERR_MEMORY,
    ZSIL_ERR_FORMAT,
    ZSIL_ERR_UNSUPPORTED,
    ZSIL_ERR_NOT_FOUND,
    ZSIL_ERR_IO,
    ZSIL_ERR_THROWN,
    ZSIL_ERR_HOST,
    ZSIL_ERR_INTERNAL,
} ZsilStatus;

enum {
    ZSIL_T_MODULE = 0x00,
    ZSIL_T_TYPEREF = 0x01,
    ZSIL_T_TYPEDEF = 0x02,
    ZSIL_T_FIELDPTR = 0x03,
    ZSIL_T_FIELD = 0x04,
    ZSIL_T_METHODPTR = 0x05,
    ZSIL_T_METHODDEF = 0x06,
    ZSIL_T_PARAMPTR = 0x07,
    ZSIL_T_PARAM = 0x08,
    ZSIL_T_INTERFACEIMPL = 0x09,
    ZSIL_T_MEMBERREF = 0x0A,
    ZSIL_T_CONSTANT = 0x0B,
    ZSIL_T_CUSTOMATTRIBUTE = 0x0C,
    ZSIL_T_FIELDMARSHAL = 0x0D,
    ZSIL_T_DECLSECURITY = 0x0E,
    ZSIL_T_CLASSLAYOUT = 0x0F,
    ZSIL_T_FIELDLAYOUT = 0x10,
    ZSIL_T_STANDALONESIG = 0x11,
    ZSIL_T_EVENTMAP = 0x12,
    ZSIL_T_EVENTPTR = 0x13,
    ZSIL_T_EVENT = 0x14,
    ZSIL_T_PROPERTYMAP = 0x15,
    ZSIL_T_PROPERTYPTR = 0x16,
    ZSIL_T_PROPERTY = 0x17,
    ZSIL_T_METHODSEMANTICS = 0x18,
    ZSIL_T_METHODIMPL = 0x19,
    ZSIL_T_MODULEREF = 0x1A,
    ZSIL_T_TYPESPEC = 0x1B,
    ZSIL_T_IMPLMAP = 0x1C,
    ZSIL_T_FIELDRVA = 0x1D,
    ZSIL_T_ENCLOG = 0x1E,
    ZSIL_T_ENCMAP = 0x1F,
    ZSIL_T_ASSEMBLY = 0x20,
    ZSIL_T_ASSEMBLYPROCESSOR = 0x21,
    ZSIL_T_ASSEMBLYOS = 0x22,
    ZSIL_T_ASSEMBLYREF = 0x23,
    ZSIL_T_ASSEMBLYREFPROCESSOR = 0x24,
    ZSIL_T_ASSEMBLYREFOS = 0x25,
    ZSIL_T_FILE = 0x26,
    ZSIL_T_EXPORTEDTYPE = 0x27,
    ZSIL_T_MANIFESTRESOURCE = 0x28,
    ZSIL_T_NESTEDCLASS = 0x29,
    ZSIL_T_GENERICPARAM = 0x2A,
    ZSIL_T_METHODSPEC = 0x2B,
    ZSIL_T_GENERICPARAMCONSTRAINT = 0x2C,
    ZSIL_T_COUNT = 0x2D,
};

typedef struct {
    uint16_t table;
    uint32_t rid;
} ZsilToken;

typedef struct {
    const uint8_t *data;
    uint32_t size;
} ZsilBlob;

typedef struct {
    uint32_t rows;
    uint32_t rowSize;
    uint8_t *data;
    uint16_t colOffset[20];
    uint8_t colCount;
} ZsilTable;

typedef struct {
    uint8_t *image;
    size_t imageSize;
    bool ownsImage;
    uint16_t sectionCount;
    struct {
        uint32_t va;
        uint32_t vsize;
        uint32_t raw;
        uint32_t rawSize;
    } sections[24];
    uint32_t cliFlags;
    uint32_t entryPointToken;
    const uint8_t *metadata;
    uint32_t metadataSize;
    const uint8_t *tablesData;
    uint32_t tablesSize;
    const uint8_t *strings;
    uint32_t stringsSize;
    const uint8_t *userStrings;
    uint32_t userStringsSize;
    const uint8_t *blob;
    uint32_t blobSize;
    const uint8_t *guid;
    uint32_t guidSize;
    uint8_t heapSizes;
    ZsilTable tables[64];
    uint32_t validMaskLow;
    uint32_t validMaskHigh;
} ZsilMeta;

ZsilStatus zsil_meta_load_file(const char *path, ZsilMeta *outMeta);
ZsilStatus zsil_meta_load_memory(const uint8_t *data, size_t size, bool copy, ZsilMeta *outMeta);
void zsil_meta_free(ZsilMeta *meta);

const uint8_t *zsil_meta_row(const ZsilMeta *meta, uint16_t table, uint32_t rid);
uint32_t zsil_meta_rows(const ZsilMeta *meta, uint16_t table);
uint32_t zsil_meta_token_rid(uint32_t token);
uint16_t zsil_meta_token_table(uint32_t token);
bool zsil_meta_token_valid(const ZsilMeta *meta, uint32_t token);

uint32_t zsil_row_u32(const uint8_t *row, uint16_t offset);
uint16_t zsil_row_u16(const uint8_t *row, uint16_t offset);
uint8_t zsil_row_u8(const uint8_t *row, uint16_t offset);

const uint8_t *zsil_meta_col(const ZsilMeta *meta, uint16_t table, uint32_t rid, uint8_t col, uint8_t *outWidth);
uint32_t zsil_meta_col_u32(const ZsilMeta *meta, uint16_t table, uint32_t rid, uint8_t col);

const char *zsil_meta_string(const ZsilMeta *meta, uint32_t index);
ZsilBlob zsil_meta_blob(const ZsilMeta *meta, uint32_t index);
ZsilBlob zsil_meta_user_string(const ZsilMeta *meta, uint32_t token);

bool zsil_rva_to_offset(const ZsilMeta *meta, uint32_t rva, uint32_t *outOffset);
uint32_t zsil_meta_coded_decode(uint32_t value, uint8_t tagBits, uint16_t *outTable, uint32_t *outRid);


typedef struct {
    const uint8_t *data;
    uint32_t size;
    uint32_t pos;
    bool error;
} ZsilSig;

void zsil_sig_init(ZsilSig *sig, ZsilBlob blob);
uint8_t zsil_sig_u8(ZsilSig *sig);
uint32_t zsil_sig_compressed(ZsilSig *sig);
uint32_t zsil_sig_token(ZsilSig *sig);
ZsilBlob zsil_sig_blob(ZsilSig *sig);

#endif
