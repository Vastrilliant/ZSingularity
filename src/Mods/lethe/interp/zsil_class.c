#include "zsil_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t td_col(const ZsilAssembly *assembly, uint32_t rid, uint8_t col) {
    return zsil_meta_col_u32(&assembly->meta, ZSIL_T_TYPEDEF, rid, col);
}

void zsil_class_register(ZsilVm *vm, ZsilClass *cls) {
    if (!vm || !cls) return;
    cls->next = vm->classes;
    vm->classes = cls;
}

void *zsil_managed_data(ZsilManagedObject *obj) {
    return obj ? (void *)obj->data : NULL;
}

static uint32_t builtin_primitive_size(ZsilBuiltinId id) {
    switch (id) {
        case ZSIL_BUILTIN_BOOLEAN:
        case ZSIL_BUILTIN_SBYTE:
        case ZSIL_BUILTIN_BYTE: return 1;
        case ZSIL_BUILTIN_CHAR:
        case ZSIL_BUILTIN_INT16:
        case ZSIL_BUILTIN_UINT16: return 2;
        case ZSIL_BUILTIN_INT32:
        case ZSIL_BUILTIN_UINT32:
        case ZSIL_BUILTIN_SINGLE: return 4;
        case ZSIL_BUILTIN_INT64:
        case ZSIL_BUILTIN_UINT64:
        case ZSIL_BUILTIN_DOUBLE:
        case ZSIL_BUILTIN_INTPTR:
        case ZSIL_BUILTIN_UINTPTR:
        case ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE: return 8;
        default: return 0;
    }
}

ZsilClass *zsil_intern_host_class(ZsilVm *vm, void *hostHandle) {
    if (!vm || !hostHandle) return NULL;
    for (ZsilClass *c = vm->classes; c; c = c->next) {
        if (c->kind == ZSIL_CLASS_HOST && c->hostHandle == hostHandle) return c;
    }
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_HOST;
    cls->hostHandle = hostHandle;
    cls->infoState = 1;
    zsil_class_register(vm, cls);
    void *parentHandle = NULL;
    if (vm->hasHost && vm->host.host_class_info) {
        int isValueType = 0, isEnum = 0, isInterface = 0;
        uint32_t valueSize = 0;
        if (vm->host.host_class_info(vm->host.user, hostHandle, &isValueType, &isEnum, &isInterface, &valueSize, &parentHandle) == ZSIL_OK) {
            cls->isValueType = isValueType != 0;
            cls->isEnum = isEnum != 0;
            cls->isInterface = isInterface != 0;
            cls->hostValueSize = valueSize;
        }
    }
    const char *name = NULL;
    if (vm->hasHost && vm->host.class_name) name = vm->host.class_name(vm->host.user, hostHandle);
    cls->typeName = zsil_arena_strdup(vm, name ? name : "<host>");
    cls->typeNamespace = zsil_arena_strdup(vm, "");
    cls->fullName = cls->typeName;
    cls->infoState = 2;
    if (parentHandle && parentHandle != hostHandle) cls->parent = zsil_intern_host_class(vm, parentHandle);
    return cls;
}

ZsilClass *zsil_builtin_class(ZsilVm *vm, ZsilBuiltinId id) {
    if (!vm || id <= 0 || id >= ZSIL_BUILTIN_COUNT) return NULL;
    if (vm->builtin[id]) return vm->builtin[id];
    static const char *kNames[ZSIL_BUILTIN_COUNT] = {
        NULL, "Object", "ValueType", "Enum", "String", "Array", "Delegate", "MulticastDelegate",
        "Type", "RuntimeTypeHandle", "Exception", "SystemException", "Exception", "Attribute",
        "Boolean", "Char", "SByte", "Byte", "Int16", "UInt16", "Int32", "UInt32", "Int64", "UInt64",
        "Single", "Double", "IntPtr", "UIntPtr",
    };
    static const ZsilBuiltinId kParents[ZSIL_BUILTIN_COUNT] = {
        ZSIL_BUILTIN_NONE, ZSIL_BUILTIN_NONE, ZSIL_BUILTIN_OBJECT, ZSIL_BUILTIN_VALUE_TYPE,
        ZSIL_BUILTIN_OBJECT, ZSIL_BUILTIN_OBJECT, ZSIL_BUILTIN_OBJECT, ZSIL_BUILTIN_DELEGATE,
        ZSIL_BUILTIN_OBJECT, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_OBJECT, ZSIL_BUILTIN_EXCEPTION,
        ZSIL_BUILTIN_EXCEPTION, ZSIL_BUILTIN_OBJECT,
        ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE,
        ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE,
        ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE,
        ZSIL_BUILTIN_VALUE_TYPE, ZSIL_BUILTIN_VALUE_TYPE,
    };
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_BUILTIN;
    cls->builtinId = id;
    cls->typeName = zsil_arena_strdup(vm, kNames[id]);
    cls->typeNamespace = zsil_arena_strdup(vm, "System");
    cls->fullName = cls->typeName;
    cls->infoState = 2;
    cls->layoutState = 2;
    cls->methodsLoaded = 1;
    cls->interfacesLoaded = 1;
    cls->flags = (id == ZSIL_BUILTIN_OBJECT) ? 0u : 0x100000u;
    if (id >= ZSIL_BUILTIN_BOOLEAN && id <= ZSIL_BUILTIN_UINTPTR) {
        cls->isValueType = 1;
        cls->hostValueSize = builtin_primitive_size(id);
    }
    if (id == ZSIL_BUILTIN_ENUM) cls->isValueType = 1;
    if (id == ZSIL_BUILTIN_RUNTIME_TYPE_HANDLE) cls->isValueType = 1;
    if (id == ZSIL_BUILTIN_ARRAY) cls->isArray = 1;
    if (id == ZSIL_BUILTIN_DELEGATE || id == ZSIL_BUILTIN_MULTICAST_DELEGATE) cls->isDelegate = 1;
    if (id == ZSIL_BUILTIN_EXCEPTION || id == ZSIL_BUILTIN_SYSTEM_EXCEPTION || id == ZSIL_BUILTIN_ATTRIBUTE) cls->flags |= ZSIL_CLASS_INTERFACE_FLAG & 0; 
    if (id == ZSIL_BUILTIN_ARRAY) cls->flags |= ZSIL_CLASS_ABSTRACT_FLAG;
    vm->builtin[id] = cls;
    zsil_class_register(vm, cls);
    if (kParents[id] != ZSIL_BUILTIN_NONE) cls->parent = zsil_builtin_class(vm, kParents[id]);
    switch (id) {
        case ZSIL_BUILTIN_OBJECT: vm->objectClass = cls; break;
        case ZSIL_BUILTIN_VALUE_TYPE: vm->valueTypeClass = cls; break;
        case ZSIL_BUILTIN_ENUM: vm->enumClass = cls; break;
        case ZSIL_BUILTIN_STRING: vm->stringClass = cls; break;
        case ZSIL_BUILTIN_ARRAY: vm->arrayClass = cls; break;
        case ZSIL_BUILTIN_DELEGATE: vm->delegateClass = cls; break;
        case ZSIL_BUILTIN_MULTICAST_DELEGATE: vm->multicastDelegateClass = cls; break;
        case ZSIL_BUILTIN_TYPE: vm->typeClass = cls; break;
        case ZSIL_BUILTIN_EXCEPTION: vm->exceptionClass = cls; break;
        default: break;
    }
    return cls;
}

static void ensure_nested_loaded(ZsilAssembly *assembly) {
    if (assembly->nestedLoaded) return;
    assembly->nestedLoaded = 1;
    uint32_t rows = zsil_meta_rows(&assembly->meta, ZSIL_T_TYPEDEF);
    assembly->nestedParent = (uint32_t *)zsil_arena_alloc(assembly->vm, sizeof(uint32_t) * (rows + 1));
    if (!assembly->nestedParent) return;
    uint32_t nestedRows = zsil_meta_rows(&assembly->meta, ZSIL_T_NESTEDCLASS);
    for (uint32_t r = 1; r <= nestedRows; r++) {
        uint32_t nested = zsil_meta_col_u32(&assembly->meta, ZSIL_T_NESTEDCLASS, r, 0);
        uint32_t enclosing = zsil_meta_col_u32(&assembly->meta, ZSIL_T_NESTEDCLASS, r, 1);
        if (nested >= 1 && nested <= rows) assembly->nestedParent[nested] = enclosing;
    }
}

static char *type_fullname(ZsilVm *vm, ZsilAssembly *assembly, uint32_t rid, int depth) {
    if (!assembly || rid == 0 || rid > zsil_meta_rows(&assembly->meta, ZSIL_T_TYPEDEF)) return zsil_arena_strdup(vm, "");
    ensure_nested_loaded(assembly);
    const char *name = zsil_meta_string(&assembly->meta, td_col(assembly, rid, 1));
    const char *ns = zsil_meta_string(&assembly->meta, td_col(assembly, rid, 2));
    if (depth < 32 && assembly->nestedParent && assembly->nestedParent[rid] != 0) {
        char *parent = type_fullname(vm, assembly, assembly->nestedParent[rid], depth + 1);
        size_t plen = strlen(parent);
        size_t nlen = strlen(name);
        char *out = (char *)zsil_arena_alloc(vm, plen + nlen + 2);
        if (!out) return parent;
        memcpy(out, parent, plen);
        out[plen] = '/';
        memcpy(out + plen + 1, name, nlen + 1);
        return out;
    }
    size_t nlen = strlen(name);
    size_t slen = strlen(ns);
    char *out = (char *)zsil_arena_alloc(vm, nlen + slen + 2);
    if (!out) return zsil_arena_strdup(vm, name);
    if (slen) {
        memcpy(out, ns, slen);
        out[slen] = '.';
        memcpy(out + slen + 1, name, nlen + 1);
    } else {
        memcpy(out, name, nlen + 1);
    }
    return out;
}

ZsilStatus zsil_typedef_row(ZsilVm *vm, ZsilClass *cls, uint32_t *flags, const char **name, const char **ns, uint32_t *extendsCoded, uint32_t *fieldStart, uint32_t *fieldEnd, uint32_t *methodStart, uint32_t *methodEnd) {
    (void)vm;
    if (!cls || !cls->assembly) return ZSIL_ERR_ARG;
    ZsilAssembly *a = cls->assembly;
    const ZsilMeta *m = &a->meta;
    uint32_t rid = cls->typeDefRid;
    uint32_t rows = zsil_meta_rows(m, ZSIL_T_TYPEDEF);
    if (rid == 0 || rid > rows) return ZSIL_ERR_ARG;
    if (flags) *flags = zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 0);
    if (name) *name = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 1));
    if (ns) *ns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 2));
    if (extendsCoded) *extendsCoded = zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 3);
    uint32_t fStart = zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 4);
    uint32_t mStart = zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 5);
    uint32_t fNext = zsil_meta_rows(m, ZSIL_T_FIELD) + 1;
    uint32_t mNext = zsil_meta_rows(m, ZSIL_T_METHODDEF) + 1;
    if (rid < rows) {
        fNext = zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid + 1, 4);
        mNext = zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid + 1, 5);
    }
    if (fStart == 0) fStart = fNext;
    if (mStart == 0) mStart = mNext;
    if (fNext < fStart) fNext = fStart;
    if (mNext < mStart) mNext = mStart;
    if (fieldStart) *fieldStart = fStart;
    if (fieldEnd) *fieldEnd = fNext;
    if (methodStart) *methodStart = mStart;
    if (methodEnd) *methodEnd = mNext;
    return ZSIL_OK;
}

ZsilStatus zsil_class_ensure_info(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return ZSIL_ERR_ARG;
    if (cls->infoState == 2) return ZSIL_OK;
    if (cls->infoState == 1) return ZSIL_OK;
    if (cls->kind != ZSIL_CLASS_INTERPRETED) {
        cls->infoState = 2;
        return ZSIL_OK;
    }
    cls->infoState = 1;
    ZsilClass *open = cls->genericDef;
    if (open) {
        if (open->infoState != 2) zsil_class_ensure_info(vm, open);
        cls->flags = open->flags;
        cls->extendsCoded = open->extendsCoded;
        cls->genericArity = 0;
        cls->openGeneric = 0;
        cls->typeName = open->typeName;
        cls->typeNamespace = open->typeNamespace;
        cls->fullName = open->fullName;
        cls->isInterface = open->isInterface;
        cls->isDelegate = open->isDelegate;
    } else {
        uint32_t flags = 0, extendsCoded = 0, fStart = 0, fEnd = 0, mStart = 0, mEnd = 0;
        const char *name = "", *ns = "";
        ZsilStatus st = zsil_typedef_row(vm, cls, &flags, &name, &ns, &extendsCoded, &fStart, &fEnd, &mStart, &mEnd);
        if (st != ZSIL_OK) {
            cls->infoState = 0;
            return st;
        }
        cls->flags = flags;
        cls->extendsCoded = extendsCoded;
        cls->typeName = zsil_arena_strdup(vm, name);
        cls->typeNamespace = zsil_arena_strdup(vm, ns);
        cls->fullName = type_fullname(vm, cls->assembly, cls->typeDefRid, 0);
        cls->isInterface = (flags & ZSIL_CLASS_INTERFACE_FLAG) != 0;
        int arity = 0;
        uint32_t gpRows = zsil_meta_rows(&cls->assembly->meta, ZSIL_T_GENERICPARAM);
        for (uint32_t r = 1; r <= gpRows; r++) {
            uint32_t owner = zsil_meta_col_u32(&cls->assembly->meta, ZSIL_T_GENERICPARAM, r, 2);
            uint16_t table = 0;
            uint32_t rid = 0;
            zsil_decode_coded(owner, ZSIL_CI_TYPEORMETHODDEF, &table, &rid);
            if (table == ZSIL_T_TYPEDEF && rid == cls->typeDefRid) arity++;
        }
        cls->genericArity = arity;
        cls->openGeneric = arity > 0 && !open;
    }
    if (cls->extendsCoded != 0) {
        uint16_t table = 0;
        uint32_t rid = 0;
        zsil_decode_coded(cls->extendsCoded, ZSIL_CI_TYPEDEFORREF, &table, &rid);
        int skip = (cls->openGeneric && table == ZSIL_T_TYPESPEC);
        if (!skip) {
            uint32_t token = ((uint32_t)table << 24) | rid;
            ZsilClass *parent = NULL;
            ZsilStatus pst = zsil_resolve_typedef_or_ref(vm, cls->assembly, token, cls, cls->typeArgs, cls->typeArgCount, &parent);
            if (pst == ZSIL_OK) cls->parent = parent;
            else if (!cls->openGeneric && !open) {
                cls->infoState = 0;
                return pst;
            }
        }
    }
    if (cls->parent) {
        ZsilClass *vt = zsil_canonical_class(vm, ZSIL_BUILTIN_VALUE_TYPE, "System", "ValueType");
        ZsilClass *en = zsil_canonical_class(vm, ZSIL_BUILTIN_ENUM, "System", "Enum");
        ZsilClass *dg = zsil_canonical_class(vm, ZSIL_BUILTIN_DELEGATE, "System", "Delegate");
        if (cls->parent == en) {
            cls->isEnum = 1;
            cls->isValueType = 1;
        } else if (cls->parent == vt) {
            cls->isValueType = 1;
        } else if (cls->parent->isEnum) {
            cls->isEnum = 1;
            cls->isValueType = 1;
        }
        if (cls->parent == dg || cls->parent->isDelegate) cls->isDelegate = 1;
    }
    cls->infoState = 2;
    return ZSIL_OK;
}

ZsilMethodDef *zsil_assembly_method_def(ZsilAssembly *assembly, uint32_t rid) {
    if (!assembly) return NULL;
    const ZsilMeta *m = &assembly->meta;
    if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_METHODDEF)) return NULL;
    if (assembly->methodDefs[rid]) return assembly->methodDefs[rid];
    ZsilMethodDef *def = (ZsilMethodDef *)zsil_arena_alloc(assembly->vm, sizeof(ZsilMethodDef));
    if (!def) return NULL;
    def->assembly = assembly;
    def->rid = rid;
    def->token = 0x06000000u | (rid & 0x00FFFFFFu);
    def->rva = zsil_meta_col_u32(m, ZSIL_T_METHODDEF, rid, 0);
    def->implFlags = (uint16_t)zsil_meta_col_u32(m, ZSIL_T_METHODDEF, rid, 1);
    def->flags = (uint16_t)zsil_meta_col_u32(m, ZSIL_T_METHODDEF, rid, 2);
    def->name = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_METHODDEF, rid, 3));
    assembly->methodDefs[rid] = def;
    return def;
}

ZsilFieldDef *zsil_assembly_field_def(ZsilAssembly *assembly, uint32_t rid) {
    if (!assembly) return NULL;
    const ZsilMeta *m = &assembly->meta;
    if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_FIELD)) return NULL;
    if (assembly->fieldDefs[rid]) return assembly->fieldDefs[rid];
    ZsilFieldDef *def = (ZsilFieldDef *)zsil_arena_alloc(assembly->vm, sizeof(ZsilFieldDef));
    if (!def) return NULL;
    def->assembly = assembly;
    def->rid = rid;
    def->token = 0x04000000u | (rid & 0x00FFFFFFu);
    def->flags = (uint16_t)zsil_meta_col_u32(m, ZSIL_T_FIELD, rid, 0);
    def->name = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_FIELD, rid, 1));
    assembly->fieldDefs[rid] = def;
    return def;
}

ZsilStatus zsil_method_def_parse(ZsilVm *vm, ZsilMethodDef *def) {
    if (!def) return ZSIL_ERR_ARG;
    if (def->parsed == 2) return ZSIL_OK;
    if (def->parsed == 1) return ZSIL_ERR_FORMAT;
    def->parsed = 1;
    ZsilMeta *m = &def->assembly->meta;
    ZsilBlob sig = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_METHODDEF, def->rid, 4));
    ZsilStatus st = zsil_parse_method_sig(vm, sig, &def->returnType, &def->paramTypes, &def->paramCount, &def->hasThis, &def->genericArity);
    if (st != ZSIL_OK) {
        def->parsed = 0;
        return st;
    }
    if (def->paramCount > 0) {
        def->paramNames = (const char **)zsil_arena_alloc(vm, sizeof(const char *) * (size_t)def->paramCount);
        if (!def->paramNames) {
            def->parsed = 0;
            return ZSIL_ERR_MEMORY;
        }
        for (int i = 0; i < def->paramCount; i++) def->paramNames[i] = "";
        uint32_t pStart = zsil_meta_col_u32(m, ZSIL_T_METHODDEF, def->rid, 5);
        uint32_t methodRows = zsil_meta_rows(m, ZSIL_T_METHODDEF);
        uint32_t paramRows = zsil_meta_rows(m, ZSIL_T_PARAM);
        uint32_t pEnd = paramRows + 1;
        if (def->rid < methodRows) {
            pEnd = zsil_meta_col_u32(m, ZSIL_T_METHODDEF, def->rid + 1, 5);
            if (pEnd < pStart) pEnd = pStart;
        }
        if (pStart >= 1 && pStart <= paramRows) {
            if (pEnd > paramRows + 1) pEnd = paramRows + 1;
            for (uint32_t p = pStart; p < pEnd; p++) {
                uint32_t seq = zsil_meta_col_u32(m, ZSIL_T_PARAM, p, 0);
                if (seq >= 1 && (int)seq <= def->paramCount) {
                    def->paramNames[seq - 1] = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_PARAM, p, 2));
                }
            }
        }
    }
    def->parsed = 2;
    return ZSIL_OK;
}

static uint32_t align_up(uint32_t value, uint32_t align) {
    if (align <= 1) return value;
    return (value + align - 1) & ~(align - 1);
}

ZsilStatus zsil_field_resolve(ZsilVm *vm, ZsilField *field) {
    if (!field) return ZSIL_ERR_ARG;
    if (field->resolved && field->type) return ZSIL_OK;
    if (!field->def) {
        if (field->type) {
            field->resolved = 1;
            return ZSIL_OK;
        }
        return ZSIL_ERR_FORMAT;
    }
    if (!field->typeRaw) {
        ZsilMeta *m = &field->def->assembly->meta;
        uint32_t rid = field->def->rid;
        ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_FIELD, rid, 2));
        ZsilStatus st = zsil_parse_field_sig(vm, blob, &field->typeRaw);
        if (st != ZSIL_OK) return st;
    }
    ZsilClass *owner = field->owner;
    ZsilRtType *rt = zsil_rt_resolve(vm, field->typeRaw, owner, owner ? owner->assembly : field->def->assembly, NULL, 0);
    if (!rt) return ZSIL_ERR_FORMAT;
    field->type = rt;
    field->resolved = 1;
    return ZSIL_OK;
}

ZsilStatus zsil_class_ensure_layout(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return ZSIL_ERR_ARG;
    if (cls->layoutState == 2) return ZSIL_OK;
    if (cls->layoutState == 1) return ZSIL_OK;
    ZsilStatus ist = zsil_class_ensure_info(vm, cls);
    if (ist != ZSIL_OK) return ist;
    if (cls->kind != ZSIL_CLASS_INTERPRETED) {
        cls->layoutState = 2;
        return ZSIL_OK;
    }
    cls->layoutState = 1;
    ZsilClass *src = cls->genericDef ? cls->genericDef : cls;
    uint32_t fStart = 0, fEnd = 0;
    ZsilStatus st = zsil_typedef_row(vm, src, NULL, NULL, NULL, NULL, &fStart, &fEnd, NULL, NULL);
    if (st != ZSIL_OK) {
        cls->layoutState = 0;
        return st;
    }
    uint32_t fieldRows = zsil_meta_rows(&cls->assembly->meta, ZSIL_T_FIELD);
    if (fEnd > fieldRows + 1) fEnd = fieldRows + 1;
    uint32_t count = fEnd > fStart ? fEnd - fStart : 0;
    if (count > 0) {
        cls->fields = (ZsilField **)zsil_arena_alloc(vm, sizeof(ZsilField *) * count);
        if (!cls->fields) {
            cls->layoutState = 0;
            return ZSIL_ERR_MEMORY;
        }
        cls->fieldCount = count;
        for (uint32_t i = 0; i < count; i++) {
            ZsilFieldDef *def = zsil_assembly_field_def(cls->assembly, fStart + i);
            if (!def) {
                cls->layoutState = 0;
                return ZSIL_ERR_FORMAT;
            }
            ZsilField *f = (ZsilField *)zsil_arena_alloc(vm, sizeof(ZsilField));
            if (!f) {
                cls->layoutState = 0;
                return ZSIL_ERR_MEMORY;
            }
            f->vm = vm;
            f->owner = cls;
            f->def = def;
            f->name = (char *)def->name;
            f->flags = def->flags;
            f->isStatic = (def->flags & 0x0010) != 0;
            cls->fields[i] = f;
        }
    }
    uint32_t offset = 0;
    if (!cls->isValueType && cls->parent && cls->parent->kind == ZSIL_CLASS_INTERPRETED) {
        ZsilStatus pst = zsil_class_ensure_layout(vm, cls->parent);
        if (pst == ZSIL_OK) offset = cls->parent->instanceSize;
    }
    for (uint32_t i = 0; i < count; i++) {
        ZsilField *f = cls->fields[i];
        if (f->isStatic) continue;
        st = zsil_field_resolve(vm, f);
        if (st != ZSIL_OK) {
            cls->layoutState = 0;
            return st;
        }
        uint32_t size = zsil_rt_storage_size(f->type);
        if (size == 0) size = 1;
        uint32_t align = size > 8 ? 8 : size;
        f->size = size;
        f->offset = align_up(offset, align);
        offset = f->offset + size;
    }
    cls->instanceSize = offset;
    if (cls->isValueType && cls->instanceSize == 0) cls->instanceSize = 1;
    uint32_t staticOffset = 0;
    for (uint32_t i = 0; i < count; i++) {
        ZsilField *f = cls->fields[i];
        if (!f->isStatic) continue;
        st = zsil_field_resolve(vm, f);
        if (st != ZSIL_OK) {
            cls->layoutState = 0;
            return st;
        }
        uint32_t size = zsil_rt_storage_size(f->type);
        if (size == 0) size = 1;
        uint32_t align = size > 8 ? 8 : size;
        f->size = size;
        f->offset = align_up(staticOffset, align);
        staticOffset = f->offset + size;
    }
    cls->staticSize = staticOffset;
    if (staticOffset > 0 && !cls->staticData) {
        cls->staticData = (uint8_t *)zsil_arena_alloc(vm, staticOffset);
        if (!cls->staticData) {
            cls->layoutState = 0;
            return ZSIL_ERR_MEMORY;
        }
    }
    cls->layoutState = 2;
    return ZSIL_OK;
}

int zsil_class_ensure_methods(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return 0;
    if (cls->methodsLoaded) return 1;
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return 0;
    cls->methodsLoaded = 1;
    if (cls->kind != ZSIL_CLASS_INTERPRETED) return 1;
    ZsilClass *src = cls->genericDef ? cls->genericDef : cls;
    uint32_t mStart = 0, mEnd = 0;
    if (zsil_typedef_row(vm, src, NULL, NULL, NULL, NULL, NULL, NULL, &mStart, &mEnd) != ZSIL_OK) return 0;
    uint32_t methodRows = zsil_meta_rows(&cls->assembly->meta, ZSIL_T_METHODDEF);
    if (mEnd > methodRows + 1) mEnd = methodRows + 1;
    uint32_t count = mEnd > mStart ? mEnd - mStart : 0;
    if (count > 0) {
        cls->methods = (ZsilMethod **)zsil_arena_alloc(vm, sizeof(ZsilMethod *) * count);
        if (!cls->methods) return 0;
        cls->methodCount = count;
        for (uint32_t i = 0; i < count; i++) {
            ZsilMethodDef *def = zsil_assembly_method_def(cls->assembly, mStart + i);
            if (!def) continue;
            if (zsil_method_def_parse(vm, def) != ZSIL_OK) continue;
            ZsilMethod *m = (ZsilMethod *)zsil_arena_alloc(vm, sizeof(ZsilMethod));
            if (!m) return 0;
            m->vm = vm;
            m->owner = cls;
            m->def = def;
            m->name = (char *)def->name;
            m->flags = def->flags;
            m->hasThis = def->hasThis;
            m->genericArity = def->genericArity;
            m->paramCount = def->paramCount;
            m->returnTypeRaw = def->returnType;
            m->paramTypesRaw = def->paramTypes;
            cls->methods[i] = m;
            if (strcmp(m->name, ".cctor") == 0 && (m->flags & 0x0010) != 0) cls->cctor = m;
        }
    }
    return 1;
}

ZsilMethod *zsil_class_get_method_by_def(ZsilVm *vm, ZsilClass *cls, ZsilMethodDef *def) {
    if (!cls || !def) return NULL;
    if (!zsil_class_ensure_methods(vm, cls)) return NULL;
    for (uint32_t i = 0; i < cls->methodCount; i++) {
        if (cls->methods[i] && cls->methods[i]->def == def) return cls->methods[i];
    }
    return NULL;
}

ZsilStatus zsil_class_find_method_def(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, ZsilMethodDef **outDef, ZsilClass **outOwner) {
    if (!cls || !name) return ZSIL_ERR_ARG;
    for (ZsilClass *c = cls; c; c = c->parent) {
        if (!zsil_class_ensure_methods(vm, c)) continue;
        for (uint32_t i = 0; i < c->methodCount; i++) {
            ZsilMethod *m = c->methods[i];
            if (!m || !m->def) continue;
            if (m->paramCount == paramCount && strcmp(m->name, name) == 0) {
                if (outDef) *outDef = m->def;
                if (outOwner) *outOwner = c;
                return ZSIL_OK;
            }
        }
        if (zsil_class_ensure_info(vm, c) != ZSIL_OK) break;
    }
    return ZSIL_ERR_NOT_FOUND;
}

static ZsilStatus find_method_named(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, ZsilMethod **outMethod, int wantDefOnly) {
    if (!cls || !name) return ZSIL_ERR_ARG;
    for (ZsilClass *c = cls; c; c = c->parent) {
        if (!zsil_class_ensure_methods(vm, c)) continue;
        for (uint32_t i = 0; i < c->methodCount; i++) {
            ZsilMethod *m = c->methods[i];
            if (!m) continue;
            if (wantDefOnly && !m->def) continue;
            if (m->paramCount == paramCount && strcmp(m->name, name) == 0) {
                if (outMethod) *outMethod = m;
                return ZSIL_OK;
            }
        }
        if (zsil_class_ensure_info(vm, c) != ZSIL_OK) break;
    }
    return ZSIL_ERR_NOT_FOUND;
}

ZsilStatus zsil_class_find_method_vm(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, ZsilMethod **outMethod) {
    return find_method_named(vm, cls, name, paramCount, outMethod, 0);
}

ZsilStatus zsil_class_get_field(ZsilVm *vm, ZsilClass *cls, ZsilFieldDef *def, ZsilField **outField) {
    if (!cls || !def || !outField) return ZSIL_ERR_ARG;
    ZsilStatus st = zsil_class_ensure_layout(vm, cls);
    if (st != ZSIL_OK) return st;
    for (uint32_t i = 0; i < cls->fieldCount; i++) {
        ZsilField *f = cls->fields[i];
        if (f && f->def == def) {
            *outField = f;
            return ZSIL_OK;
        }
    }
    return ZSIL_ERR_NOT_FOUND;
}

ZsilStatus zsil_class_find_field(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilField **outField) {
    if (!cls || !name || !outField) return ZSIL_ERR_ARG;
    for (ZsilClass *c = cls; c; c = c->parent) {
        ZsilStatus st = zsil_class_ensure_layout(vm, c);
        if (st != ZSIL_OK) return st;
        for (uint32_t i = 0; i < c->fieldCount; i++) {
            ZsilField *f = c->fields[i];
            if (f && f->name && strcmp(f->name, name) == 0) {
                *outField = f;
                return ZSIL_OK;
            }
        }
        if (zsil_class_ensure_info(vm, c) != ZSIL_OK) break;
    }
    return ZSIL_ERR_NOT_FOUND;
}

ZsilStatus zsil_method_def_body(ZsilVm *vm, ZsilMethodDef *def) {
    if (!def) return ZSIL_ERR_ARG;
    if (def->bodyParsed == 2) return ZSIL_OK;
    if (def->bodyParsed == 1) return ZSIL_ERR_FORMAT;
    def->bodyParsed = 1;
    if (def->rva == 0) {
        def->bodyParsed = 2;
        return ZSIL_OK;
    }
    ZsilMeta *m = &def->assembly->meta;
    uint32_t off = 0;
    if (!zsil_rva_to_offset(m, def->rva, &off)) {
        def->bodyParsed = 0;
        return ZSIL_ERR_FORMAT;
    }
    const uint8_t *img = m->image;
    size_t imgSize = m->imageSize;
    if ((size_t)off >= imgSize) {
        def->bodyParsed = 0;
        return ZSIL_ERR_FORMAT;
    }
    const uint8_t *p = img + off;
    size_t remain = imgSize - off;
    uint8_t b0 = p[0];
    size_t codeOff = 0;
    uint32_t flags = 0;
    if ((b0 & 3) == 2) {
        def->ilSize = (uint32_t)(b0 >> 2);
        def->maxStack = 8;
        def->localSigToken = 0;
        codeOff = 1;
    } else if ((b0 & 3) == 3) {
        if (remain < 12) {
            def->bodyParsed = 0;
            return ZSIL_ERR_FORMAT;
        }
        uint16_t flagsSize = zsil_rd16(p);
        flags = flagsSize & 0x0FFF;
        uint32_t headerSize = (uint32_t)(flagsSize >> 12) * 4u;
        if (headerSize < 12 || headerSize > remain) {
            def->bodyParsed = 0;
            return ZSIL_ERR_FORMAT;
        }
        def->maxStack = zsil_rd16(p + 2);
        def->ilSize = zsil_rd32(p + 4);
        def->localSigToken = zsil_rd32(p + 8);
        codeOff = headerSize;
    } else {
        def->bodyParsed = 0;
        return ZSIL_ERR_FORMAT;
    }
    if (codeOff + def->ilSize > remain) {
        def->bodyParsed = 0;
        return ZSIL_ERR_FORMAT;
    }
    def->ilCode = (uint8_t *)(p + codeOff);
    if ((flags & 0x8) != 0) {
        size_t pos = (codeOff + def->ilSize + 3u) & ~(size_t)3u;
        while (pos + 4 <= remain) {
            const uint8_t *sect = p + pos;
            uint8_t kind = sect[0];
            if ((kind & 0x3F) != 0x01) break;
            int fat = (kind & 0x40) != 0;
            uint32_t dataSize = fat ? ((uint32_t)sect[1] | ((uint32_t)sect[2] << 8) | ((uint32_t)sect[3] << 16)) : sect[1];
            if (dataSize < 4 || pos + dataSize > remain) break;
            uint32_t clauseSize = fat ? 24u : 12u;
            uint32_t headerSize = 4;
            if (dataSize < headerSize) break;
            uint32_t n = (dataSize - headerSize) / clauseSize;
            if (n > 0) {
                uint32_t old = (uint32_t)def->clauseCount;
                ZsilEhClause *arr = (ZsilEhClause *)zsil_arena_alloc(vm, sizeof(ZsilEhClause) * (old + n));
                if (!arr) break;
                if (old && def->clauses) memcpy(arr, def->clauses, sizeof(ZsilEhClause) * old);
                for (uint32_t i = 0; i < n; i++) {
                    const uint8_t *c = sect + headerSize + (size_t)i * clauseSize;
                    ZsilEhClause *e = &arr[old + i];
                    memset(e, 0, sizeof(*e));
                    if (fat) {
                        e->flags = zsil_rd32(c);
                        e->tryOffset = zsil_rd32(c + 4);
                        e->tryLength = zsil_rd32(c + 8);
                        e->handlerOffset = zsil_rd32(c + 12);
                        e->handlerLength = zsil_rd32(c + 16);
                        e->classToken = zsil_rd32(c + 20);
                    } else {
                        e->flags = zsil_rd16(c);
                        e->tryOffset = zsil_rd16(c + 2);
                        e->tryLength = c[4];
                        e->handlerOffset = zsil_rd16(c + 5);
                        e->handlerLength = c[7];
                        e->classToken = zsil_rd32(c + 8);
                    }
                }
                def->clauses = arr;
                def->clauseCount = (int)(old + n);
            }
            pos += dataSize;
            pos = (pos + 3u) & ~(size_t)3u;
            if ((kind & 0x80) == 0) break;
        }
    }
    def->bodyParsed = 2;
    return ZSIL_OK;
}

ZsilStatus zsil_ensure_cctor(ZsilVm *vm, ZsilClass *cls) {
    if (!vm || !cls) return ZSIL_ERR_ARG;
    if (cls->cctorState == 2) return ZSIL_OK;
    if (cls->cctorState == 1) return ZSIL_OK;
    cls->cctorState = 1;
    ZsilStatus ist = zsil_class_ensure_info(vm, cls);
    if (ist != ZSIL_OK) {
        cls->cctorState = 0;
        return ist;
    }
    if (cls->kind != ZSIL_CLASS_INTERPRETED) {
        cls->cctorState = 2;
        return ZSIL_OK;
    }
    if (!zsil_class_ensure_methods(vm, cls)) {
        cls->cctorState = 0;
        return ZSIL_ERR_FORMAT;
    }
    if (cls->genericDef && cls->genericDef->cctor) {
        ZsilMethodDef *def = cls->genericDef->cctor->def;
        if (!cls->cctor) cls->cctor = zsil_class_get_method_by_def(vm, cls, def);
    }
    if (cls->cctor) {
        ZsilMethodInst *inst = zsil_method_inst_get(vm, cls->cctor, NULL, 0);
        if (!inst) {
            cls->cctorState = 0;
            return ZSIL_ERR_MEMORY;
        }
        ZsilStatus st = zsil_exec_method(vm, inst, NULL, NULL, 0, NULL);
        if (st != ZSIL_OK) {
            cls->cctorState = 0;
            return st;
        }
    }
    cls->cctorState = 2;
    return ZSIL_OK;
}

ZsilClass *zsil_array_class(ZsilVm *vm, ZsilRtType *elem, int rank, ZsilRtType **outArrayRt) {
    if (!vm || !elem || rank != 1) return NULL;
    for (ZsilClass *c = vm->classes; c; c = c->next) {
        if (c->kind == ZSIL_CLASS_ARRAY && c->arrayElem == elem && c->arrayRank == rank) {
            if (outArrayRt) {
                for (ZsilRtType *rt = vm->rtTypes; rt; rt = rt->next) {
                    if (rt->kind == ZSIL_RT_SZARRAY && rt->elem == elem && rt->cls == c) {
                        *outArrayRt = rt;
                        return c;
                    }
                }
                if (outArrayRt) *outArrayRt = zsil_rt_intern(vm, ZSIL_RT_SZARRAY, c, elem, 0);
            }
            return c;
        }
    }
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_ARRAY;
    cls->isArray = 1;
    cls->arrayRank = rank;
    cls->arrayElem = elem;
    cls->instanceSize = 0;
    cls->infoState = 2;
    cls->layoutState = 2;
    cls->methodsLoaded = 1;
    cls->interfacesLoaded = 1;
    cls->typeNamespace = zsil_arena_strdup(vm, "");
    const char *elemName = zsil_arena_strdup(vm, "?");
    if (elem->cls) {
        if (zsil_class_ensure_info(vm, elem->cls) == ZSIL_OK) elemName = elem->cls->fullName ? elem->cls->fullName : elem->cls->typeName;
    } else if (elem->kind == 0x0E) {
        elemName = "System.String";
    } else if (elem->kind == 0x0C) {
        elemName = "System.Single";
    } else if (elem->kind == 0x0D) {
        elemName = "System.Double";
    } else if (elem->kind == 0x0A) {
        elemName = "System.Int64";
    } else if (elem->kind == 0x08) {
        elemName = "System.Int32";
    }
    size_t len = strlen(elemName);
    char *nm = (char *)zsil_arena_alloc(vm, len + 3);
    if (nm) {
        memcpy(nm, elemName, len);
        nm[len] = '[';
        nm[len + 1] = ']';
        nm[len + 2] = 0;
    }
    cls->typeName = nm ? nm : zsil_arena_strdup(vm, "[]");
    cls->fullName = cls->typeName;
    cls->isValueType = 0;
    ZsilClass *arrBase = zsil_canonical_class(vm, ZSIL_BUILTIN_ARRAY, "System", "Array");
    cls->parent = arrBase;
    zsil_class_register(vm, cls);
    ZsilRtType *rt = zsil_rt_intern(vm, ZSIL_RT_SZARRAY, cls, elem, 0);
    if (outArrayRt) *outArrayRt = rt;
    return cls;
}

ZsilClass *zsil_class_of_value(ZsilVm *vm, const ZsilValue *value) {
    if (!value) return NULL;
    if (value->kind == ZSIL_V_OBJ && value->v.p) {
        ZsilManagedObject *obj = (ZsilManagedObject *)value->v.p;
        return obj->cls;
    }
    if (value->kind == ZSIL_V_HOST && value->v.p && vm && vm->hasHost && vm->host.object_class) {
        void *handle = NULL;
        if (vm->host.object_class(vm->host.user, value->v.p, &handle) == ZSIL_OK && handle) return zsil_intern_host_class(vm, handle);
    }
    return NULL;
}

uint32_t zsil_class_size(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return 0;
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return 0;
    if (cls->kind == ZSIL_CLASS_BUILTIN) {
        if (cls->builtinId == ZSIL_BUILTIN_ENUM) return 4;
        uint32_t sz = builtin_primitive_size(cls->builtinId);
        return sz ? sz : 8;
    }
    if (cls->kind == ZSIL_CLASS_HOST) return cls->hostValueSize ? cls->hostValueSize : 8;
    if (cls->kind == ZSIL_CLASS_ARRAY) return 0;
    if (zsil_class_ensure_layout(vm, cls) != ZSIL_OK) return 0;
    return cls->instanceSize;
}

static ZsilStatus load_interfaces_impl(ZsilVm *vm, ZsilClass *cls) {
    if (cls->interfacesLoaded) return ZSIL_OK;
    cls->interfacesLoaded = 1;
    if (cls->kind != ZSIL_CLASS_INTERPRETED || !cls->assembly) return ZSIL_OK;
    uint32_t sourceRid = cls->genericDef ? cls->genericDef->typeDefRid : cls->typeDefRid;
    const ZsilMeta *m = &cls->assembly->meta;
    uint32_t rows = zsil_meta_rows(m, ZSIL_T_INTERFACEIMPL);
    uint32_t count = 0;
    for (uint32_t r = 1; r <= rows; r++) {
        if (zsil_meta_col_u32(m, ZSIL_T_INTERFACEIMPL, r, 0) == sourceRid) count++;
    }
    if (count == 0) return ZSIL_OK;
    cls->interfaces = (ZsilClass **)zsil_arena_alloc(vm, sizeof(ZsilClass *) * count);
    if (!cls->interfaces) return ZSIL_ERR_MEMORY;
    uint32_t idx = 0;
    for (uint32_t r = 1; r <= rows && idx < count; r++) {
        if (zsil_meta_col_u32(m, ZSIL_T_INTERFACEIMPL, r, 0) != sourceRid) continue;
        uint32_t coded = zsil_meta_col_u32(m, ZSIL_T_INTERFACEIMPL, r, 1);
        uint16_t table = 0;
        uint32_t rid = 0;
        zsil_decode_coded(coded, ZSIL_CI_TYPEDEFORREF, &table, &rid);
        uint32_t token = ((uint32_t)table << 24) | rid;
        ZsilClass *iface = NULL;
        if (zsil_resolve_typedef_or_ref(vm, cls->assembly, token, cls, cls->typeArgs, cls->typeArgCount, &iface) == ZSIL_OK) {
            cls->interfaces[idx++] = iface;
        }
    }
    cls->interfaceCount = idx;
    return ZSIL_OK;
}

ZsilStatus zsil_class_load_interfaces(ZsilVm *vm, ZsilClass *cls) {
    if (!cls) return ZSIL_ERR_ARG;
    return load_interfaces_impl(vm, cls);
}

static int iface_assignable(ZsilVm *vm, ZsilClass *source, ZsilClass *target, int depth) {
    if (!source) return 0;
    if (source == target) return 1;
    if (depth > 32) return 0;
    if (zsil_class_ensure_info(vm, source) != ZSIL_OK) return 0;
    if (source->genericDef && target->genericDef && source->genericDef == target->genericDef) {
        if (source->typeArgCount == target->typeArgCount) {
            int ok = 1;
            for (int i = 0; i < source->typeArgCount; i++) {
                if (source->typeArgs[i] != target->typeArgs[i]) {
                    if (!(source->typeArgs[i] && target->typeArgs[i] && source->typeArgs[i]->cls && target->typeArgs[i]->cls &&
                          source->typeArgs[i]->cls->isInterface == 0 && 0)) { ok = 0; break; }
                }
            }
            if (ok) return 1;
        }
    }
    if (load_interfaces_impl(vm, source) != ZSIL_OK) return 0;
    for (uint32_t i = 0; i < source->interfaceCount; i++) {
        if (iface_assignable(vm, source->interfaces[i], target, depth + 1)) return 1;
    }
    if (source->parent) return iface_assignable(vm, source->parent, target, depth + 1);
    return 0;
}

int zsil_class_is_assignable(ZsilVm *vm, ZsilClass *source, ZsilClass *target) {
    if (!source || !target) return 0;
    if (source == target) return 1;
    if (source->kind == ZSIL_CLASS_HOST && target->kind == ZSIL_CLASS_HOST && vm->hasHost && vm->host.class_is_assignable) {
        return vm->host.class_is_assignable(vm->host.user, source->hostHandle, target->hostHandle) != 0;
    }
    if (zsil_class_ensure_info(vm, source) != ZSIL_OK) return 0;
    if (zsil_class_ensure_info(vm, target) != ZSIL_OK) return 0;
    if (source->kind == ZSIL_CLASS_HOST && target->kind == ZSIL_CLASS_HOST && vm->hasHost && vm->host.class_is_assignable) {
        return vm->host.class_is_assignable(vm->host.user, source->hostHandle, target->hostHandle) != 0;
    }
    if (source->isArray && target->isArray) {
        if (!source->arrayElem || !target->arrayElem) return 0;
        if (source->arrayElem == target->arrayElem) return 1;
        if (source->arrayElem->cls && target->arrayElem->cls && zsil_class_is_assignable(vm, source->arrayElem->cls, target->arrayElem->cls)) return 1;
        return 0;
    }
    for (ZsilClass *c = source; c; c = c->parent) {
        if (c == target) return 1;
        if (c->interfacesLoaded || load_interfaces_impl(vm, c) == ZSIL_OK) {
            for (uint32_t i = 0; i < c->interfaceCount; i++) {
                if (iface_assignable(vm, c->interfaces[i], target, 0)) return 1;
            }
        }
        if (zsil_class_ensure_info(vm, c) != ZSIL_OK) break;
    }
    return 0;
}

int zsil_class_is_subclass_of(ZsilVm *vm, ZsilClass *cls, const char *namespaze, const char *name) {
    if (!cls) return 0;
    for (ZsilClass *c = cls; c; c = c->parent) {
        if (zsil_class_ensure_info(vm, c) != ZSIL_OK) break;
        if (c->typeName && c->typeNamespace && strcmp(c->typeName, name) == 0 && strcmp(c->typeNamespace, namespaze) == 0) return 1;
    }
    return 0;
}

static ZsilClass *instantiate_fallback_class(ZsilVm *vm, ZsilClass *openClass, ZsilRtType **args, int argCount) {
    for (ZsilClass *c = vm->classes; c; c = c->next) {
        if (c->kind == ZSIL_CLASS_BUILTIN && c->builtinId == 0 && c->assembly == NULL &&
            c->genericDef == openClass && c->typeArgCount == argCount) {
            int same = 1;
            for (int i = 0; i < argCount; i++) {
                if (c->typeArgs[i] != args[i]) { same = 0; break; }
            }
            if (same) return c;
        }
    }
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_BUILTIN;
    cls->builtinId = 0;
    cls->genericDef = openClass;
    cls->typeArgCount = argCount;
    if (argCount > 0) {
        cls->typeArgs = (ZsilRtType **)zsil_arena_alloc(vm, sizeof(ZsilRtType *) * (size_t)argCount);
        if (!cls->typeArgs) return NULL;
        for (int i = 0; i < argCount; i++) cls->typeArgs[i] = args[i];
    }
    cls->typeName = openClass->typeName ? openClass->typeName : "Generic";
    cls->typeNamespace = openClass->typeNamespace ? openClass->typeNamespace : "";
    cls->fullName = openClass->fullName ? openClass->fullName : cls->typeName;
    cls->isInterface = openClass->isInterface;
    cls->infoState = 2;
    cls->layoutState = 2;
    cls->methodsLoaded = 1;
    cls->interfacesLoaded = 1;
    cls->parent = zsil_canonical_class(vm, ZSIL_BUILTIN_OBJECT, "System", "Object");
    zsil_class_register(vm, cls);
    return cls;
}

ZsilClass *zsil_class_instantiate(ZsilVm *vm, ZsilClass *openClass, ZsilRtType **args, int argCount) {
    if (!vm || !openClass || argCount < 0) return NULL;
    if (zsil_class_ensure_info(vm, openClass) != ZSIL_OK) return NULL;
    if (openClass->kind == ZSIL_CLASS_HOST) {
        void **handles = NULL;
        if (argCount > 0) handles = (void **)calloc((size_t)argCount, sizeof(void *));
        for (int i = 0; i < argCount; i++) {
            if (!args[i] || !zsil_rt_host_class_for_arg(vm, args[i], handles ? &handles[i] : NULL)) {
                free(handles);
                ZsilClass *fallback = instantiate_fallback_class(vm, openClass, args, argCount);
                zsil_log(vm, 2, "host could not resolve generic argument %d for %s`%d, using interpreter fallback", i, openClass->typeName ? openClass->typeName : "?", argCount);
                return fallback;
            }
        }
        void *outHandle = NULL;
        ZsilStatus ist = ZSIL_ERR_NOT_FOUND;
        if (vm->hasHost && vm->host.inflate_type) {
            ist = vm->host.inflate_type(vm->host.user, openClass->hostHandle, handles, argCount, &outHandle);
            free(handles);
            if (ist == ZSIL_OK && outHandle) return zsil_intern_host_class(vm, outHandle);
        } else {
            free(handles);
        }
        ZsilClass *fallback = instantiate_fallback_class(vm, openClass, args, argCount);
        zsil_log(vm, 2, "host could not inflate %s`%d (status %d), using interpreter fallback", openClass->typeName ? openClass->typeName : "?", argCount, (int)ist);
        return fallback;
    }
    if (openClass->kind != ZSIL_CLASS_INTERPRETED) {
        return instantiate_fallback_class(vm, openClass, args, argCount);
    }
    for (ZsilClass *c = vm->classes; c; c = c->next) {
        if (c->kind == ZSIL_CLASS_INTERPRETED && c->genericDef == openClass && c->typeArgCount == argCount) {
            int same = 1;
            for (int i = 0; i < argCount; i++) {
                if (c->typeArgs[i] != args[i]) { same = 0; break; }
            }
            if (same) return c;
        }
    }
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_INTERPRETED;
    cls->assembly = openClass->assembly;
    cls->typeDefRid = openClass->typeDefRid;
    cls->genericDef = openClass;
    cls->typeArgCount = argCount;
    if (argCount > 0) {
        cls->typeArgs = (ZsilRtType **)zsil_arena_alloc(vm, sizeof(ZsilRtType *) * (size_t)argCount);
        if (!cls->typeArgs) return NULL;
        for (int i = 0; i < argCount; i++) cls->typeArgs[i] = args[i];
    }
    cls->typeName = openClass->typeName;
    cls->typeNamespace = openClass->typeNamespace;
    cls->fullName = openClass->fullName;
    cls->flags = openClass->flags;
    zsil_class_register(vm, cls);
    if (zsil_class_ensure_info(vm, cls) != ZSIL_OK) return NULL;
    return cls;
}

static int host_type_unsupported(ZsilClass *cls) {
    return cls && cls->kind == ZSIL_CLASS_BUILTIN && cls->builtinId == 0 && cls->genericDef != NULL;
}

ZsilStatus zsil_class_build_host_sig(ZsilVm *vm, ZsilMethod *method, ZsilHostSig *outSig) {
    if (!vm || !method || !outSig) return ZSIL_ERR_ARG;
    memset(outSig, 0, sizeof(*outSig));
    ZsilClass *owner = method->owner;
    ZsilClass *src = owner && owner->genericDef ? owner->genericDef : owner;
    ZsilMethodDef *def = method->def;
    ZsilType *retRaw = method->returnTypeRaw;
    ZsilType **paramRaw = method->paramTypesRaw;
    if (def) {
        if (zsil_method_def_parse(vm, def) != ZSIL_OK) return ZSIL_ERR_FORMAT;
        retRaw = def->returnType;
        paramRaw = def->paramTypes;
        outSig->genericArity = def->genericArity;
    } else if (src && zsil_class_ensure_info(vm, src) == ZSIL_OK) {
        outSig->genericArity = method->genericArity;
    }
    ZsilRtType **methodArgs = NULL;
    int methodArgCount = 0;
    (void)methodArgs;
    (void)methodArgCount;
    if (!retRaw || !method) return ZSIL_ERR_FORMAT;
    ZsilAssembly *sigAsm = method->sigAssembly ? method->sigAssembly : (owner ? owner->assembly : NULL);
    ZsilRtType *ret = zsil_rt_resolve(vm, retRaw, owner, sigAsm, NULL, 0);
    if (!ret) return ZSIL_ERR_FORMAT;
    outSig->hasThis = method->hasThis;
    outSig->paramCount = method->paramCount;
    if (method->paramCount > 24) return ZSIL_ERR_UNSUPPORTED;
    outSig->returnEt = ret->kind;
    if (ret->cls) {
        void *h = NULL;
        if (zsil_rt_host_class_for_arg(vm, ret, &h)) outSig->returnHostClass = h;
        else if (host_type_unsupported(ret->cls)) {
            zsil_set_error(vm, "host method %s returns unresolved generic type %s", method->name ? method->name : "?", ret->cls->typeName ? ret->cls->typeName : "?");
            return ZSIL_ERR_FORMAT;
        }
    }
    for (int i = 0; i < method->paramCount; i++) {
        ZsilRtType *pt = zsil_rt_resolve(vm, paramRaw[i], owner, sigAsm, NULL, 0);
        if (!pt) return ZSIL_ERR_FORMAT;
        ZsilRtType *inner = pt;
        if (pt->kind == ZSIL_RT_BYREF) {
            outSig->params[i].byref = 1;
            inner = pt->elem;
        }
        if (!inner) return ZSIL_ERR_FORMAT;
        outSig->params[i].et = inner->kind;
        if (inner->cls) {
            void *h = NULL;
            if (zsil_rt_host_class_for_arg(vm, inner, &h)) outSig->params[i].hostClass = h;
            else if (host_type_unsupported(inner->cls)) {
                zsil_set_error(vm, "host method %s parameter %d has unresolved generic type %s", method->name ? method->name : "?", i, inner->cls->typeName ? inner->cls->typeName : "?");
                return ZSIL_ERR_FORMAT;
            }
        }
    }
    return ZSIL_OK;
}

static void build_owner_maps(ZsilAssembly *assembly) {
    ZsilVm *vm = assembly->vm;
    const ZsilMeta *m = &assembly->meta;
    uint32_t mRows = zsil_meta_rows(m, ZSIL_T_METHODDEF);
    uint32_t fRows = zsil_meta_rows(m, ZSIL_T_FIELD);
    assembly->methodDefs = (ZsilMethodDef **)zsil_arena_alloc(vm, sizeof(ZsilMethodDef *) * (mRows + 1));
    assembly->fieldDefs = (ZsilFieldDef **)zsil_arena_alloc(vm, sizeof(ZsilFieldDef *) * (fRows + 1));
    assembly->methodOwnerTypeDef = (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * (mRows + 1));
    assembly->fieldOwnerTypeDef = (uint32_t *)zsil_arena_alloc(vm, sizeof(uint32_t) * (fRows + 1));
    if (!assembly->methodDefs || !assembly->fieldDefs || !assembly->methodOwnerTypeDef || !assembly->fieldOwnerTypeDef) return;
    uint32_t tRows = zsil_meta_rows(m, ZSIL_T_TYPEDEF);
    for (uint32_t rid = 1; rid <= tRows; rid++) {
        uint32_t fStart = 0, fEnd = 0, mStart = 0, mEnd = 0;
        ZsilClass tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.assembly = assembly;
        tmp.typeDefRid = rid;
        if (zsil_typedef_row(vm, &tmp, NULL, NULL, NULL, NULL, &fStart, &fEnd, &mStart, &mEnd) != ZSIL_OK) continue;
        if (fStart > fEnd) continue;
        for (uint32_t r = fStart; r < fEnd && r <= fRows; r++) assembly->fieldOwnerTypeDef[r] = rid;
        if (mStart > mEnd) continue;
        for (uint32_t r = mStart; r < mEnd && r <= mRows; r++) assembly->methodOwnerTypeDef[r] = rid;
    }
    uint32_t trRows = zsil_meta_rows(m, ZSIL_T_TYPEREF);
    assembly->typeRefCache = (ZsilClass **)zsil_arena_alloc(vm, sizeof(ZsilClass *) * (trRows + 1));
}

static ZsilAssembly *create_assembly(ZsilVm *vm, ZsilMeta *meta, const char *name) {
    ZsilAssembly *a = (ZsilAssembly *)zsil_arena_alloc(vm, sizeof(ZsilAssembly));
    if (!a) return NULL;
    a->vm = vm;
    a->meta = *meta;
    memset(meta, 0, sizeof(*meta));
    uint32_t aRows = zsil_meta_rows(&a->meta, ZSIL_T_ASSEMBLY);
    if (name && name[0]) {
        a->name = zsil_arena_strdup(vm, name);
    } else if (aRows >= 1) {
        a->name = zsil_arena_strdup(vm, zsil_meta_string(&a->meta, zsil_meta_col_u32(&a->meta, ZSIL_T_ASSEMBLY, 1, 7)));
    } else {
        a->name = zsil_arena_strdup(vm, "assembly");
    }
    if (!a->name) return NULL;
    a->typeCount = zsil_meta_rows(&a->meta, ZSIL_T_TYPEDEF);
    a->types = (ZsilClass **)zsil_arena_alloc(vm, sizeof(ZsilClass *) * (a->typeCount + 1));
    a->methodDefCount = zsil_meta_rows(&a->meta, ZSIL_T_METHODDEF);
    a->fieldDefCount = zsil_meta_rows(&a->meta, ZSIL_T_FIELD);
    build_owner_maps(a);
    a->next = vm->assemblies;
    vm->assemblies = a;
    return a;
}

ZsilClass *zsil_assembly_open_class(ZsilVm *vm, ZsilAssembly *assembly, uint32_t rid) {
    if (!vm || !assembly || rid == 0 || rid > assembly->typeCount) return NULL;
    if (assembly->types[rid - 1]) return assembly->types[rid - 1];
    ZsilClass *cls = (ZsilClass *)zsil_arena_alloc(vm, sizeof(ZsilClass));
    if (!cls) return NULL;
    cls->vm = vm;
    cls->kind = ZSIL_CLASS_INTERPRETED;
    cls->assembly = assembly;
    cls->typeDefRid = rid;
    assembly->types[rid - 1] = cls;
    zsil_class_register(vm, cls);
    return cls;
}

ZsilStatus zsil_vm_load_memory(ZsilVm *vm, const char *name, const uint8_t *data, size_t size, ZsilAssembly **outAssembly) {
    if (!vm || !data) return ZSIL_ERR_ARG;
    ZsilMeta meta;
    ZsilStatus st = zsil_meta_load_memory(data, size, true, &meta);
    if (st != ZSIL_OK) return st;
    ZsilAssembly *a = create_assembly(vm, &meta, name);
    if (!a) {
        zsil_meta_free(&meta);
        return ZSIL_ERR_MEMORY;
    }
    if (outAssembly) *outAssembly = a;
    return ZSIL_OK;
}

ZsilStatus zsil_vm_load_assembly(ZsilVm *vm, const char *path, ZsilAssembly **outAssembly) {
    if (!vm || !path) return ZSIL_ERR_ARG;
    ZsilMeta meta;
    ZsilStatus st = zsil_meta_load_file(path, &meta);
    if (st != ZSIL_OK) return st;
    ZsilAssembly *a = create_assembly(vm, &meta, NULL);
    if (!a) {
        zsil_meta_free(&meta);
        return ZSIL_ERR_MEMORY;
    }
    if (!a->name || strcmp(a->name, "assembly") == 0) {
        const char *base = path;
        for (const char *p = path; *p; p++) {
            if (*p == '/' || *p == '\\') base = p + 1;
        }
        size_t len = strlen(base);
        if (len > 4 && (strcmp(base + len - 4, ".dll") == 0 || strcmp(base + len - 4, ".exe") == 0)) len -= 4;
        char *nm = (char *)zsil_arena_alloc(vm, len + 1);
        if (nm) {
            memcpy(nm, base, len);
            nm[len] = 0;
            a->name = nm;
        }
    }
    if (outAssembly) *outAssembly = a;
    return ZSIL_OK;
}

ZsilAssembly *zsil_vm_first_assembly(ZsilVm *vm) {
    return vm ? vm->assemblies : NULL;
}

ZsilAssembly *zsil_vm_next_assembly(ZsilAssembly *assembly) {
    return assembly ? assembly->next : NULL;
}

const char *zsil_assembly_name(ZsilAssembly *assembly) {
    return assembly && assembly->name ? assembly->name : "";
}

uint32_t zsil_assembly_type_count(ZsilAssembly *assembly) {
    return assembly ? assembly->typeCount : 0;
}

ZsilClass *zsil_assembly_type_at(ZsilAssembly *assembly, uint32_t index) {
    if (!assembly || index >= assembly->typeCount) return NULL;
    return zsil_assembly_open_class(assembly->vm, assembly, index + 1);
}

ZsilStatus zsil_vm_find_type(ZsilAssembly *assembly, const char *namespaze, const char *name, ZsilClass **outClass) {
    if (!assembly || !name) return ZSIL_ERR_ARG;
    for (uint32_t rid = 1; rid <= assembly->typeCount; rid++) {
        const ZsilMeta *m = &assembly->meta;
        const char *tn = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 1));
        const char *tns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 2));
        if (strcmp(tn, name) == 0 && (!namespaze || strcmp(tns, namespaze) == 0)) {
            if (outClass) *outClass = zsil_assembly_open_class(assembly->vm, assembly, rid);
            return ZSIL_OK;
        }
    }
    return ZSIL_ERR_NOT_FOUND;
}

const char *zsil_class_name(ZsilClass *cls) {
    if (!cls) return "";
    if (cls->vm && zsil_class_ensure_info(cls->vm, cls) != ZSIL_OK) return "";
    return cls->typeName ? cls->typeName : "";
}

const char *zsil_class_namespace(ZsilClass *cls) {
    if (!cls) return "";
    if (cls->vm && zsil_class_ensure_info(cls->vm, cls) != ZSIL_OK) return "";
    return cls->typeNamespace ? cls->typeNamespace : "";
}

ZsilClass *zsil_class_parent(ZsilClass *cls) {
    if (!cls) return NULL;
    if (cls->vm && zsil_class_ensure_info(cls->vm, cls) != ZSIL_OK) return NULL;
    return cls->parent;
}

uint32_t zsil_class_attribute_count(ZsilClass *cls) {
    if (!cls || !cls->assembly) return 0;
    ZsilMeta *m = &cls->assembly->meta;
    uint32_t rows = zsil_meta_rows(m, ZSIL_T_CUSTOMATTRIBUTE);
    uint32_t target = cls->genericDef ? cls->genericDef->typeDefRid : cls->typeDefRid;
    uint32_t count = 0;
    for (uint32_t r = 1; r <= rows; r++) {
        uint32_t parent = zsil_meta_col_u32(m, ZSIL_T_CUSTOMATTRIBUTE, r, 0);
        uint16_t table = 0;
        uint32_t rid = 0;
        zsil_decode_coded(parent, ZSIL_CI_HASCUSTOMATTRIBUTE, &table, &rid);
        if (table == ZSIL_T_TYPEDEF && rid == target) count++;
    }
    return count;
}

bool zsil_class_is_value_type(ZsilClass *cls) {
    if (!cls) return false;
    if (cls->vm && zsil_class_ensure_info(cls->vm, cls) != ZSIL_OK) return false;
    return cls->isValueType != 0;
}

const char *zsil_method_name(ZsilMethod *method) {
    return method && method->name ? method->name : "";
}

ZsilClass *zsil_method_declaring_class(ZsilMethod *method) {
    return method ? method->owner : NULL;
}

uint32_t zsil_method_param_count(ZsilMethod *method) {
    if (!method) return 0;
    if (method->def && method->vm) zsil_method_def_parse(method->vm, method->def);
    return (uint32_t)method->paramCount;
}

ZsilMethod *zsil_class_add_host_method(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilType *ret, ZsilType **params, int paramCount, int hasThis, int genericArity, uint16_t flags) {
    if (!vm || !cls || !name) return NULL;
    if (!zsil_class_ensure_methods(vm, cls)) return NULL;
    for (uint32_t i = 0; i < cls->methodCount; i++) {
        ZsilMethod *m = cls->methods[i];
        if (!m || (m->def != NULL)) continue;
        if (strcmp(m->name, name) != 0 || m->paramCount != paramCount || m->hasThis != hasThis || m->genericArity != genericArity) continue;
        if (!zsil_type_equal_raw(m->returnTypeRaw, ret)) continue;
        int same = 1;
        for (int i = 0; i < paramCount; i++) {
            if (!zsil_type_equal_raw(m->paramTypesRaw[i], params[i])) { same = 0; break; }
        }
        if (same) return m;
    }
    ZsilMethod *m = (ZsilMethod *)zsil_arena_alloc(vm, sizeof(ZsilMethod));
    if (!m) return NULL;
    m->vm = vm;
    m->owner = cls;
    m->def = NULL;
    m->name = zsil_arena_strdup(vm, name);
    m->flags = flags;
    m->hasThis = hasThis;
    m->genericArity = genericArity;
    m->paramCount = paramCount;
    m->returnTypeRaw = ret;
    m->paramTypesRaw = params;
    m->isHost = cls->kind == ZSIL_CLASS_HOST;
    m->isBuiltin = cls->kind == ZSIL_CLASS_BUILTIN;
    ZsilMethod **arr = (ZsilMethod **)zsil_arena_alloc(vm, sizeof(ZsilMethod *) * (cls->methodCount + 1));
    if (!arr) return NULL;
    if (cls->methodCount && cls->methods) memcpy(arr, cls->methods, sizeof(ZsilMethod *) * cls->methodCount);
    arr[cls->methodCount] = m;
    cls->methods = arr;
    cls->methodCount++;
    return m;
}


ZsilStatus zsil_method_inst_resolve_full(ZsilVm *vm, ZsilMethodInst *inst) {
    if (!inst || inst->state == 2) return ZSIL_OK;
    if (!vm || !inst->method) return ZSIL_ERR_ARG;
    ZsilMethod *method = inst->method;
    ZsilClass *owner = method->owner;
    ZsilMethodDef *def = method->def;
    ZsilType *retRaw = method->returnTypeRaw;
    ZsilType **paramRaw = method->paramTypesRaw;
    if (def) {
        ZsilStatus st = zsil_method_def_parse(vm, def);
        if (st != ZSIL_OK) return st;
        retRaw = def->returnType;
        paramRaw = def->paramTypes;
        inst->hasThis = def->hasThis;
        inst->paramCount = def->paramCount;
    } else {
        inst->hasThis = method->hasThis;
        inst->paramCount = method->paramCount;
    }
    inst->state = 1;
    if (!retRaw) {
        inst->state = 0;
        return ZSIL_ERR_FORMAT;
    }
    inst->returnType = zsil_rt_resolve(vm, retRaw, owner, method->sigAssembly ? method->sigAssembly : (owner ? owner->assembly : NULL), inst->methodArgs, inst->methodArgCount);
    if (!inst->returnType) {
        inst->state = 0;
        return ZSIL_ERR_FORMAT;
    }
    if (inst->paramCount > 0) {
        inst->paramTypes = (ZsilRtType **)zsil_arena_alloc(vm, sizeof(ZsilRtType *) * (size_t)inst->paramCount);
        if (!inst->paramTypes) {
            inst->state = 0;
            return ZSIL_ERR_MEMORY;
        }
        if (!paramRaw) {
            inst->state = 0;
            return ZSIL_ERR_FORMAT;
        }
        for (int i = 0; i < inst->paramCount; i++) {
            inst->paramTypes[i] = zsil_rt_resolve(vm, paramRaw[i], owner, method->sigAssembly ? method->sigAssembly : (owner ? owner->assembly : NULL), inst->methodArgs, inst->methodArgCount);
            if (!inst->paramTypes[i]) {
                inst->state = 0;
                return ZSIL_ERR_FORMAT;
            }
        }
    }
    if (owner) inst->thisType = zsil_rt_for_class(vm, owner);
    inst->state = 2;
    return ZSIL_OK;
}

ZsilMethodInst *zsil_method_inst_get(ZsilVm *vm, ZsilMethod *method, ZsilRtType **methodArgs, int methodArgCount) {
    if (!vm || !method) return NULL;
    for (ZsilMethodInst *it = vm->insts; it; it = it->next) {
        if (it->method == method && it->methodArgCount == methodArgCount) {
            int same = 1;
            for (int i = 0; i < methodArgCount; i++) {
                if (it->methodArgs[i] != methodArgs[i]) { same = 0; break; }
            }
            if (same) return it;
        }
    }
    ZsilMethodInst *it = (ZsilMethodInst *)zsil_arena_alloc(vm, sizeof(ZsilMethodInst));
    if (!it) return NULL;
    it->vm = vm;
    it->method = method;
    it->methodArgCount = methodArgCount;
    if (methodArgCount > 0) {
        it->methodArgs = (ZsilRtType **)zsil_arena_alloc(vm, sizeof(ZsilRtType *) * (size_t)methodArgCount);
        if (!it->methodArgs) return NULL;
        for (int i = 0; i < methodArgCount; i++) it->methodArgs[i] = methodArgs[i];
    }
    it->next = vm->insts;
    vm->insts = it;
    if (zsil_method_inst_resolve_full(vm, it) != ZSIL_OK) return NULL;
    return it;
}

int zsil_method_inst_param_count(ZsilMethodInst *inst) {
    if (!inst) return 0;
    if (inst->state != 2 && inst->vm) zsil_method_inst_resolve_full(inst->vm, inst);
    return inst->paramCount;
}

const char *zsil_method_inst_name(ZsilMethodInst *inst) {
    return inst && inst->method ? zsil_method_name(inst->method) : "";
}

bool zsil_method_inst_has_this(ZsilMethodInst *inst) {
    if (!inst) return false;
    if (inst->state != 2 && inst->vm) zsil_method_inst_resolve_full(inst->vm, inst);
    return inst->hasThis != 0;
}

bool zsil_method_inst_returns_void(ZsilMethodInst *inst) {
    if (!inst) return true;
    if (inst->state != 2 && inst->vm) zsil_method_inst_resolve_full(inst->vm, inst);
    return inst->returnType == NULL || zsil_rt_is_void(inst->returnType);
}

ZsilMethodInst *zsil_method_inst_for(ZsilMethod *method, int methodArgCount) {
    if (!method || !method->vm) return NULL;
    return zsil_method_inst_get(method->vm, method, NULL, methodArgCount);
}
