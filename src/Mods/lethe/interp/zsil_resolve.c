#include "zsil_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ZsilStatus zsil_decode_coded(uint32_t value, int coded, uint16_t *outTable, uint32_t *outRid) {
    static const uint8_t kRS[] = { 0x00, 0x1A, 0x23, 0x01, 0xFF };
    static const uint8_t kTDR[] = { 0x02, 0x01, 0x1B, 0xFF };
    static const uint8_t kHC[] = { 0x04, 0x08, 0x17, 0xFF };
    static const uint8_t kHCA[] = { 0x06, 0x04, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x00, 0x0E, 0x17, 0x14, 0x11, 0x1A, 0x1B, 0x20, 0x23, 0x26, 0x27, 0x28, 0x2A, 0x2C, 0x2B, 0xFF };
    static const uint8_t kHFM[] = { 0x04, 0x08, 0xFF };
    static const uint8_t kHDS[] = { 0x02, 0x06, 0x20, 0xFF };
    static const uint8_t kHS[] = { 0x14, 0x17, 0xFF };
    static const uint8_t kMDOR[] = { 0x06, 0x0A, 0xFF };
    static const uint8_t kMF[] = { 0x04, 0x06, 0xFF };
    static const uint8_t kIMPL[] = { 0x26, 0x23, 0x27, 0xFF };
    static const uint8_t kCAT[] = { 0xFF, 0xFF, 0x06, 0x0A, 0xFF, 0xFF, 0xFF, 0xFF };
    static const uint8_t kTMD[] = { 0x02, 0x06, 0xFF };
    static const uint8_t kMRP[] = { 0x02, 0x01, 0x1A, 0x06, 0x1B, 0xFF, 0xFF, 0xFF };
    const uint8_t *map = NULL;
    uint8_t bits = 0;
    uint8_t len = 0;
    switch (coded) {
        case ZSIL_CI_RESOLUTIONSCOPE: map = kRS; bits = 2; len = 4; break;
        case ZSIL_CI_TYPEDEFORREF: map = kTDR; bits = 2; len = 3; break;
        case ZSIL_CI_HASCONSTANT: map = kHC; bits = 2; len = 3; break;
        case ZSIL_CI_HASCUSTOMATTRIBUTE: map = kHCA; bits = 5; len = 22; break;
        case ZSIL_CI_HASFIELDMARSHAL: map = kHFM; bits = 1; len = 2; break;
        case ZSIL_CI_HASDECLSECURITY: map = kHDS; bits = 2; len = 3; break;
        case ZSIL_CI_HASSEMANTICS: map = kHS; bits = 1; len = 2; break;
        case ZSIL_CI_METHODDEFORREF: map = kMDOR; bits = 1; len = 2; break;
        case ZSIL_CI_MEMBERFORWARDED: map = kMF; bits = 1; len = 2; break;
        case ZSIL_CI_IMPLEMENTATION: map = kIMPL; bits = 2; len = 3; break;
        case ZSIL_CI_CUSTOMATTRIBUTETYPE: map = kCAT; bits = 3; len = 8; break;
        case ZSIL_CI_TYPEORMETHODDEF: map = kTMD; bits = 1; len = 2; break;
        case ZSIL_CI_MEMBERREFPARENT: map = kMRP; bits = 3; len = 5; break;
        default: return ZSIL_ERR_ARG;
    }
    uint32_t tag = value & ((1u << bits) - 1u);
    if (tag >= len || map[tag] == 0xFF) return ZSIL_ERR_FORMAT;
    if (outTable) *outTable = map[tag];
    if (outRid) *outRid = value >> bits;
    return ZSIL_OK;
}

int zsil_type_equal_raw(const ZsilType *a, const ZsilType *b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    if (a->et != b->et) return 0;
    switch (a->et) {
        case 0x11:
        case 0x12:
            return a->token == b->token;
        case 0x0F:
        case 0x10:
        case 0x1D:
            return zsil_type_equal_raw(a->elem, b->elem);
        case 0x14:
            return a->rank == b->rank && zsil_type_equal_raw(a->elem, b->elem);
        case 0x13:
        case 0x1E:
            return a->paramIndex == b->paramIndex;
        case ZSIL_RT_GENERICINST: {
            if (!a->genericDef || !b->genericDef) return 0;
            if (a->genericDef->et != b->genericDef->et || a->genericDef->token != b->genericDef->token) return 0;
            if (a->argCount != b->argCount) return 0;
            for (uint32_t i = 0; i < a->argCount; i++) {
                if (!zsil_type_equal_raw(a->args[i], b->args[i])) return 0;
            }
            return 1;
        }
        default:
            return 1;
    }
}

static ZsilClass *find_typedef_in_assembly(ZsilVm *vm, ZsilAssembly *assembly, const char *ns, const char *name) {
    if (!assembly || !name) return NULL;
    const ZsilMeta *m = &assembly->meta;
    uint32_t rows = zsil_meta_rows(m, ZSIL_T_TYPEDEF);
    for (uint32_t rid = 1; rid <= rows; rid++) {
        const char *tn = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 1));
        if (strcmp(tn, name) != 0) continue;
        const char *tns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, rid, 2));
        if (ns && ns[0] && strcmp(tns, ns) != 0) continue;
        if ((!ns || !ns[0]) && tns[0] != 0) continue;
        return zsil_assembly_open_class(vm, assembly, rid);
    }
    return NULL;
}

static ZsilClass *find_type_all_loaded(ZsilVm *vm, const char *ns, const char *name) {
    for (ZsilAssembly *a = vm->assemblies; a; a = a->next) {
        ZsilClass *c = find_typedef_in_assembly(vm, a, ns, name);
        if (c) return c;
    }
    return NULL;
}

static ZsilClass *find_nested_declared(ZsilVm *vm, ZsilAssembly *assembly, uint32_t enclosingRid, const char *name) {
    if (!assembly || enclosingRid == 0) return NULL;
    const ZsilMeta *m = &assembly->meta;
    uint32_t rows = zsil_meta_rows(m, ZSIL_T_TYPEDEF);
    uint32_t ncRows = zsil_meta_rows(m, ZSIL_T_NESTEDCLASS);
    for (uint32_t r = 1; r <= ncRows; r++) {
        if (zsil_meta_col_u32(m, ZSIL_T_NESTEDCLASS, r, 1) != enclosingRid) continue;
        uint32_t nested = zsil_meta_col_u32(m, ZSIL_T_NESTEDCLASS, r, 0);
        if (nested < 1 || nested > rows) continue;
        const char *tn = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEDEF, nested, 1));
        if (strcmp(tn, name) == 0) return zsil_assembly_open_class(vm, assembly, nested);
    }
    return NULL;
}

ZsilClass *zsil_resolve_typeref(ZsilVm *vm, ZsilAssembly *assembly, uint32_t rid) {
    if (!vm || !assembly) return NULL;
    const ZsilMeta *m = &assembly->meta;
    uint32_t rows = zsil_meta_rows(m, ZSIL_T_TYPEREF);
    if (rid == 0 || rid > rows) return NULL;
    if (assembly->typeRefCache && assembly->typeRefCache[rid]) return assembly->typeRefCache[rid];
    if (assembly->typeRefCache) assembly->typeRefCache[rid] = (ZsilClass *)1;
    uint32_t scope = zsil_meta_col_u32(m, ZSIL_T_TYPEREF, rid, 0);
    const char *name = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEREF, rid, 1));
    const char *ns = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_TYPEREF, rid, 2));
    ZsilClass *result = NULL;
    uint16_t scopeTable = 0;
    uint32_t scopeRid = 0;
    if (scope != 0) zsil_decode_coded(scope, ZSIL_CI_RESOLUTIONSCOPE, &scopeTable, &scopeRid);
    if (scope != 0 && scopeTable == 0x23) {
        const char *asmName = "";
        if (scopeRid >= 1 && scopeRid <= zsil_meta_rows(m, ZSIL_T_ASSEMBLYREF)) {
            asmName = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_ASSEMBLYREF, scopeRid, 6));
        }
        for (ZsilAssembly *a = vm->assemblies; a; a = a->next) {
            if (strcmp(a->name, asmName) == 0) {
                result = find_typedef_in_assembly(vm, a, ns, name);
                if (result) break;
            }
        }
        if (!result) result = find_type_all_loaded(vm, ns, name);
        if (!result) {
            ZsilStatus st = ZSIL_ERR_NOT_FOUND;
            result = zsil_find_external_class(vm, asmName, ns, name, &st);
        }
    } else if (scope != 0 && scopeTable == 0x01) {
        ZsilClass *enclosing = zsil_resolve_typeref(vm, assembly, scopeRid);
        if (enclosing) {
            if (enclosing->kind == ZSIL_CLASS_HOST && vm->hasHost && vm->host.resolve_type) {
                ZsilHostTypeName hn;
                hn.assembly = "";
                hn.namespaze = ns;
                hn.name = name;
                hn.enclosingHostClass = enclosing->hostHandle;
                void *handle = NULL;
                if (vm->host.resolve_type(vm->host.user, &hn, &handle) == ZSIL_OK && handle) {
                    result = zsil_intern_host_class(vm, handle);
                }
            }
            if (!result && enclosing->assembly) {
                result = find_nested_declared(vm, enclosing->assembly, enclosing->typeDefRid, name);
            }
        }
    } else {
        result = find_typedef_in_assembly(vm, assembly, ns, name);
        if (!result) result = find_type_all_loaded(vm, ns, name);
        if (!result) {
            ZsilStatus st = ZSIL_ERR_NOT_FOUND;
            result = zsil_find_external_class(vm, assembly->name, ns, name, &st);
        }
    }
    if (assembly->typeRefCache) assembly->typeRefCache[rid] = result;
    return result;
}

static ZsilStatus parse_typespec_blob(ZsilVm *vm, ZsilAssembly *assembly, uint32_t rid, ZsilType **outType) {
    if (!assembly || !outType) return ZSIL_ERR_ARG;
    const ZsilMeta *m = &assembly->meta;
    if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_TYPESPEC)) return ZSIL_ERR_ARG;
    ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_TYPESPEC, rid, 0));
    ZsilSig sig;
    zsil_sig_init(&sig, blob);
    return zsil_parse_type(vm, &sig, outType);
}

ZsilStatus zsil_resolve_typedef_or_ref(ZsilVm *vm, ZsilAssembly *assembly, uint32_t token, ZsilClass *owner, ZsilRtType **methodArgs, int methodArgCount, ZsilClass **outClass) {
    if (!vm || !outClass) return ZSIL_ERR_ARG;
    uint16_t table = (uint16_t)(token >> 24);
    uint32_t rid = token & 0x00FFFFFFu;
    ZsilClass *cls = NULL;
    if (table == ZSIL_T_TYPEDEF) {
        if (!assembly) return ZSIL_ERR_ARG;
        cls = zsil_assembly_open_class(vm, assembly, rid);
    } else if (table == ZSIL_T_TYPEREF) {
        if (!assembly) return ZSIL_ERR_ARG;
        cls = zsil_resolve_typeref(vm, assembly, rid);
    } else if (table == ZSIL_T_TYPESPEC) {
        if (!assembly) return ZSIL_ERR_ARG;
        ZsilType *type = NULL;
        ZsilStatus st = parse_typespec_blob(vm, assembly, rid, &type);
        if (st != ZSIL_OK) return st;
        ZsilRtType *rt = zsil_rt_resolve(vm, type, owner, assembly, methodArgs, methodArgCount);
        if (!rt) return ZSIL_ERR_FORMAT;
        cls = rt->cls;
        if (!cls) cls = zsil_rt_boxed_class(vm, rt);
        if (!cls) return ZSIL_ERR_NOT_FOUND;
    } else {
        return ZSIL_ERR_FORMAT;
    }
    if (!cls) return ZSIL_ERR_NOT_FOUND;
    *outClass = cls;
    return ZSIL_OK;
}

static ZsilRtType *rt_string(ZsilVm *vm) {
    ZsilClass *cls = zsil_canonical_class(vm, ZSIL_BUILTIN_STRING, "System", "String");
    if (!cls) return NULL;
    ZsilRtType *rt = zsil_rt_intern(vm, 0x0E, cls, NULL, 0);
    return rt;
}

static ZsilRtType *rt_object(ZsilVm *vm) {
    ZsilClass *cls = zsil_canonical_class(vm, ZSIL_BUILTIN_OBJECT, "System", "Object");
    if (!cls) return NULL;
    return zsil_rt_intern(vm, 0x1C, cls, NULL, 0);
}

ZsilRtType *zsil_rt_resolve(ZsilVm *vm, ZsilType *type, ZsilClass *owner, ZsilAssembly *sigAssembly, ZsilRtType **methodArgs, int methodArgCount) {
    if (!vm || !type) return NULL;
    switch (type->et) {
        case 0x01:
        case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09:
        case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x18: case 0x19:
            return zsil_rt_primitive(vm, type->et);
        case 0x0E:
            return rt_string(vm);
        case 0x1C:
            return rt_object(vm);
        case 0x0F:
            return zsil_rt_intern(vm, 0x0F, NULL, NULL, 0);
        case 0x16:
            return zsil_rt_primitive(vm, 0x16);
        case 0x10: {
            ZsilRtType *inner = zsil_rt_resolve(vm, type->elem, owner, sigAssembly, methodArgs, methodArgCount);
            if (!inner) return NULL;
            return zsil_rt_byref(vm, inner);
        }
        case 0x1D: {
            ZsilRtType *inner = zsil_rt_resolve(vm, type->elem, owner, sigAssembly, methodArgs, methodArgCount);
            if (!inner) return NULL;
            return zsil_rt_szarray(vm, inner);
        }
        case 0x14: {
            ZsilRtType *inner = zsil_rt_resolve(vm, type->elem, owner, sigAssembly, methodArgs, methodArgCount);
            if (!inner) return NULL;
            if (type->rank <= 1) return zsil_rt_szarray(vm, inner);
            ZsilRtType *arrRt = NULL;
            ZsilClass *arrCls = zsil_array_class(vm, inner, (int)type->rank, &arrRt);
            (void)arrCls;
            return arrRt;
        }
        case 0x13: {
            if (owner && owner->typeArgs && type->paramIndex < (uint32_t)owner->typeArgCount) {
                return owner->typeArgs[type->paramIndex];
            }
            if (owner && owner->openGeneric) return rt_object(vm);
            return NULL;
        }
        case 0x1E: {
            if (methodArgs && type->paramIndex < (uint32_t)methodArgCount) return methodArgs[type->paramIndex];
            return NULL;
        }
        case ZSIL_RT_GENERICINST: {
            if (!type->genericDef || !sigAssembly) return NULL;
            uint8_t gdEt = type->genericDef->et;
            if (gdEt != 0x11 && gdEt != 0x12) return NULL;
            ZsilClass *openCls = NULL;
            ZsilStatus st = zsil_resolve_typedef_or_ref(vm, sigAssembly, type->genericDef->token, owner, methodArgs, methodArgCount, &openCls);
            if (st != ZSIL_OK || !openCls) return NULL;
            if (type->argCount > 64) return NULL;
            ZsilRtType *args[64];
            for (uint32_t i = 0; i < type->argCount; i++) {
                args[i] = zsil_rt_resolve(vm, type->args[i], owner, sigAssembly, methodArgs, methodArgCount);
                if (!args[i]) return NULL;
            }
            ZsilClass *inst = zsil_class_instantiate(vm, openCls, args, (int)type->argCount);
            if (!inst) return NULL;
            return zsil_rt_for_class(vm, inst);
        }
        case 0x11:
        case 0x12: {
            if (!sigAssembly) return NULL;
            ZsilClass *cls = NULL;
            ZsilStatus st = zsil_resolve_typedef_or_ref(vm, sigAssembly, type->token, owner, methodArgs, methodArgCount, &cls);
            if (st != ZSIL_OK || !cls) return NULL;
            if (cls->kind == ZSIL_CLASS_INTERPRETED && cls->openGeneric) return NULL;
            return zsil_rt_for_class(vm, cls);
        }
        case 0x1B:
            return zsil_rt_intern(vm, 0x1B, NULL, NULL, 0);
        default:
            return NULL;
    }
}

static ZsilClass *resolve_member_parent(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerArgCount, uint32_t coded, int *outOk) {
    if (outOk) *outOk = 0;
    ZsilAssembly *assembly = callerClass ? callerClass->assembly : NULL;
    if (!assembly) return NULL;
    uint16_t table = 0;
    uint32_t rid = 0;
    if (zsil_decode_coded(coded, ZSIL_CI_MEMBERREFPARENT, &table, &rid) != ZSIL_OK) return NULL;
    if (table == ZSIL_T_TYPEDEF) {
        ZsilClass *c = zsil_assembly_open_class(vm, assembly, rid);
        if (outOk) *outOk = c != NULL;
        return c;
    }
    if (table == ZSIL_T_TYPEREF) {
        ZsilClass *c = zsil_resolve_typeref(vm, assembly, rid);
        if (outOk) *outOk = c != NULL;
        return c;
    }
    if (table == ZSIL_T_TYPESPEC) {
        ZsilType *type = NULL;
        if (parse_typespec_blob(vm, assembly, rid, &type) != ZSIL_OK) return NULL;
        ZsilRtType *rt = zsil_rt_resolve(vm, type, callerClass, assembly, callerMethodArgs, callerArgCount);
        if (!rt) return NULL;
        ZsilClass *c = rt->cls ? rt->cls : zsil_rt_boxed_class(vm, rt);
        if (outOk) *outOk = c != NULL;
        return c;
    }
    return NULL;
}

ZsilStatus zsil_resolve_field_token(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerMethodArgCount, uint32_t token, ZsilField **outField) {
    if (!vm || !outField) return ZSIL_ERR_ARG;
    uint16_t table = (uint16_t)(token >> 24);
    uint32_t rid = token & 0x00FFFFFFu;
    ZsilAssembly *assembly = callerClass ? callerClass->assembly : NULL;
    if (!assembly) return ZSIL_ERR_ARG;
    if (table == ZSIL_T_FIELD) {
        const ZsilMeta *m = &assembly->meta;
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_FIELD)) return ZSIL_ERR_FORMAT;
        ZsilFieldDef *def = zsil_assembly_field_def(assembly, rid);
        if (!def) return ZSIL_ERR_FORMAT;
        uint32_t ownerRid = assembly->fieldOwnerTypeDef ? assembly->fieldOwnerTypeDef[rid] : 0;
        if (ownerRid == 0) return ZSIL_ERR_FORMAT;
        ZsilClass *openOwner = zsil_assembly_open_class(vm, assembly, ownerRid);
        if (!openOwner) return ZSIL_ERR_FORMAT;
        ZsilClass *target = openOwner;
        for (ZsilClass *c = callerClass; c; c = zsil_class_parent(c)) {
            if (c == openOwner || c->genericDef == openOwner) {
                target = c;
                break;
            }
        }
        ZsilField *field = NULL;
        ZsilStatus st = zsil_class_get_field(vm, target, def, &field);
        if (st != ZSIL_OK) return st;
        *outField = field;
        return ZSIL_OK;
    }
    if (table == ZSIL_T_MEMBERREF) {
        const ZsilMeta *m = &assembly->meta;
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_MEMBERREF)) return ZSIL_ERR_FORMAT;
        uint32_t parentCoded = zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 0);
        const char *name = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 1));
        ZsilBlob sigBlob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 2));
        int ok = 0;
        ZsilClass *parent = resolve_member_parent(vm, callerClass, callerMethodArgs, callerMethodArgCount, parentCoded, &ok);
        if (!ok || !parent) return ZSIL_ERR_NOT_FOUND;
        ZsilField *field = NULL;
        ZsilStatus st = zsil_class_find_field(vm, parent, name, &field);
        if (st == ZSIL_OK) {
            *outField = field;
            return ZSIL_OK;
        }
        ZsilType *typeRaw = NULL;
        ZsilSig sig;
        zsil_sig_init(&sig, sigBlob);
        if (zsil_parse_field_sig(vm, sigBlob, &typeRaw) != ZSIL_OK) {
            zsil_sig_init(&sig, sigBlob);
            if (zsil_parse_type(vm, &sig, &typeRaw) != ZSIL_OK) typeRaw = NULL;
        }
        ZsilRtType *ft = typeRaw ? zsil_rt_resolve(vm, typeRaw, callerClass, assembly, callerMethodArgs, callerMethodArgCount) : NULL;
        ZsilField *f = (ZsilField *)zsil_arena_alloc(vm, sizeof(ZsilField));
        if (!f) return ZSIL_ERR_MEMORY;
        f->vm = vm;
        f->owner = parent;
        f->name = zsil_arena_strdup(vm, name);
        f->def = NULL;
        f->typeRaw = typeRaw;
        f->type = ft;
        f->resolved = ft != NULL;
        f->size = ft ? zsil_rt_storage_size(ft) : 8;
        if (parent->kind == ZSIL_CLASS_HOST) {
            f->isHost = 1;
            if (vm->hasHost && vm->host.resolve_field) {
                void *h = NULL;
                if (vm->host.resolve_field(vm->host.user, parent->hostHandle, name, &h) == ZSIL_OK && h) {
                    f->hostHandle = h;
                    if (vm->host.field_is_static) f->isStatic = vm->host.field_is_static(vm->host.user, h) != 0;
                }
            }
            if (outField) *outField = f;
            return ZSIL_OK;
        }
        if (parent->kind == ZSIL_CLASS_BUILTIN) {
            f->isBuiltin = 1;
            f->isStatic = (strcmp(name, "Empty") == 0 || strcmp(name, "MaxValue") == 0 || strcmp(name, "MinValue") == 0 || strcmp(name, "Zero") == 0 || strcmp(name, "NaN") == 0 || strcmp(name, "PositiveInfinity") == 0 || strcmp(name, "NegativeInfinity") == 0);
            f->flags = f->isStatic ? 0x0018 : 0x0006;
            ZsilField **arr = (ZsilField **)zsil_arena_alloc(vm, sizeof(ZsilField *) * (parent->fieldCount + 1));
            if (!arr) return ZSIL_ERR_MEMORY;
            if (parent->fieldCount && parent->fields) memcpy(arr, parent->fields, sizeof(ZsilField *) * parent->fieldCount);
            arr[parent->fieldCount] = f;
            parent->fields = arr;
            parent->fieldCount++;
            if (outField) *outField = f;
            return ZSIL_OK;
        }
        return ZSIL_ERR_NOT_FOUND;
    }
    return ZSIL_ERR_FORMAT;
}

ZsilStatus zsil_class_find_method_by_sig(ZsilVm *vm, ZsilClass *cls, const char *name, ZsilType *returnType, ZsilType **paramTypes, int paramCount, ZsilClass **outOwner, ZsilMethodDef **outDef, ZsilMethod **outMethod) {
    if (!vm || !cls || !name) return ZSIL_ERR_ARG;
    for (ZsilClass *c = cls; c; c = zsil_class_parent(c)) {
        if (!zsil_class_ensure_methods(vm, c)) continue;
        for (uint32_t i = 0; i < c->methodCount; i++) {
            ZsilMethod *m = c->methods[i];
            if (!m) continue;
            if (m->paramCount != paramCount) continue;
            if (strcmp(m->name, name) != 0) continue;
            ZsilType *mret = m->returnTypeRaw;
            ZsilType **mparams = m->paramTypesRaw;
            if (m->def) {
                if (zsil_method_def_parse(vm, m->def) != ZSIL_OK) continue;
                mret = m->def->returnType;
                mparams = m->def->paramTypes;
            }
            if (!zsil_type_equal_raw(returnType, mret)) continue;
            int ok = 1;
            for (int p = 0; p < paramCount; p++) {
                if (!zsil_type_equal_raw(paramTypes[p], mparams[p])) { ok = 0; break; }
            }
            if (!ok) continue;
            if (outOwner) *outOwner = c;
            if (outDef) *outDef = m->def;
            if (outMethod) *outMethod = m;
            return ZSIL_OK;
        }
        if (zsil_class_ensure_info(vm, c) != ZSIL_OK) break;
    }
    return ZSIL_ERR_NOT_FOUND;
}

int zsil_method_inst_matches_sig(ZsilVm *vm, ZsilMethodInst *inst, ZsilType *returnType, ZsilType **paramTypes, int paramCount) {
    if (!vm || !inst || inst->state != 2) return 0;
    if (inst->paramCount != paramCount) return 0;
    ZsilClass *owner = inst->method ? inst->method->owner : NULL;
    ZsilAssembly *as = owner ? owner->assembly : NULL;
    ZsilRtType *rt = zsil_rt_resolve(vm, returnType, owner, as, inst->methodArgs, inst->methodArgCount);
    if (rt != inst->returnType) return 0;
    for (int i = 0; i < paramCount; i++) {
        ZsilRtType *pt = zsil_rt_resolve(vm, paramTypes[i], owner, as, inst->methodArgs, inst->methodArgCount);
        if (pt != inst->paramTypes[i]) return 0;
    }
    return 1;
}

ZsilStatus zsil_resolve_method_token(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerMethodArgCount, uint32_t token, ZsilMethod **outMethod, ZsilRtType ***outMethodArgs, int *outMethodArgCount) {
    if (!vm || !outMethod) return ZSIL_ERR_ARG;
    *outMethod = NULL;
    if (outMethodArgs) *outMethodArgs = NULL;
    if (outMethodArgCount) *outMethodArgCount = 0;
    uint16_t table = (uint16_t)(token >> 24);
    uint32_t rid = token & 0x00FFFFFFu;
    ZsilAssembly *assembly = callerClass ? callerClass->assembly : NULL;
    if (!assembly) return ZSIL_ERR_ARG;
    if (table == ZSIL_T_METHODDEF) {
        const ZsilMeta *m = &assembly->meta;
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_METHODDEF)) return ZSIL_ERR_FORMAT;
        uint32_t ownerRid = assembly->methodOwnerTypeDef ? assembly->methodOwnerTypeDef[rid] : 0;
        if (ownerRid == 0) return ZSIL_ERR_FORMAT;
        ZsilClass *openOwner = zsil_assembly_open_class(vm, assembly, ownerRid);
        if (!openOwner) return ZSIL_ERR_FORMAT;
        ZsilClass *target = openOwner;
        for (ZsilClass *c = callerClass; c; c = zsil_class_parent(c)) {
            if (c == openOwner || c->genericDef == openOwner) {
                target = c;
                break;
            }
        }
        ZsilMethodDef *def = zsil_assembly_method_def(assembly, rid);
        ZsilMethod *method = zsil_class_get_method_by_def(vm, target, def);
        if (!method) return ZSIL_ERR_NOT_FOUND;
        *outMethod = method;
        return ZSIL_OK;
    }
    if (table == ZSIL_T_METHODSPEC) {
        const ZsilMeta *m = &assembly->meta;
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_METHODSPEC)) return ZSIL_ERR_FORMAT;
        uint32_t methodCoded = zsil_meta_col_u32(m, ZSIL_T_METHODSPEC, rid, 0);
        uint16_t mt = 0;
        uint32_t mrid = 0;
        if (zsil_decode_coded(methodCoded, ZSIL_CI_METHODDEFORREF, &mt, &mrid) != ZSIL_OK) return ZSIL_ERR_FORMAT;
        uint32_t methodToken = ((uint32_t)mt << 24) | mrid;
        ZsilMethod *baseMethod = NULL;
        ZsilRtType **unusedArgs = NULL;
        int unusedCount = 0;
        ZsilStatus st = zsil_resolve_method_token(vm, callerClass, callerMethodArgs, callerMethodArgCount, methodToken, &baseMethod, &unusedArgs, &unusedCount);
        if (st != ZSIL_OK) return st;
        ZsilBlob blob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_METHODSPEC, rid, 1));
        ZsilSig sig;
        zsil_sig_init(&sig, blob);
        uint8_t lead = zsil_sig_u8(&sig);
        if (lead != 0x0A || sig.error) return ZSIL_ERR_FORMAT;
        uint32_t count = zsil_sig_compressed(&sig);
        if (sig.error || count > 32) return ZSIL_ERR_FORMAT;
        ZsilRtType **args = NULL;
        if (count > 0) {
            args = (ZsilRtType **)zsil_arena_alloc(vm, sizeof(ZsilRtType *) * count);
            if (!args) return ZSIL_ERR_MEMORY;
            for (uint32_t i = 0; i < count; i++) {
                ZsilType *argType = NULL;
                st = zsil_parse_type(vm, &sig, &argType);
                if (st != ZSIL_OK) return st;
                args[i] = zsil_rt_resolve(vm, argType, callerClass, assembly, callerMethodArgs, callerMethodArgCount);
                if (!args[i]) return ZSIL_ERR_FORMAT;
            }
        }
        *outMethod = baseMethod;
        if (outMethodArgs) *outMethodArgs = args;
        if (outMethodArgCount) *outMethodArgCount = (int)count;
        return ZSIL_OK;
    }
    if (table == ZSIL_T_MEMBERREF) {
        const ZsilMeta *m = &assembly->meta;
        if (rid == 0 || rid > zsil_meta_rows(m, ZSIL_T_MEMBERREF)) return ZSIL_ERR_FORMAT;
        uint32_t parentCoded = zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 0);
        const char *name = zsil_meta_string(m, zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 1));
        ZsilBlob sigBlob = zsil_meta_blob(m, zsil_meta_col_u32(m, ZSIL_T_MEMBERREF, rid, 2));
        ZsilType *retRaw = NULL;
        ZsilType **paramsRaw = NULL;
        int paramCount = 0;
        int hasThis = 0;
        int genericArity = 0;
        ZsilStatus st = zsil_parse_method_sig(vm, sigBlob, &retRaw, &paramsRaw, &paramCount, &hasThis, &genericArity);
        if (st != ZSIL_OK) return st;
        int ok = 0;
        ZsilClass *parent = resolve_member_parent(vm, callerClass, callerMethodArgs, callerMethodArgCount, parentCoded, &ok);
        if (!ok || !parent) return ZSIL_ERR_NOT_FOUND;
        ZsilClass *foundOwner = NULL;
        ZsilMethodDef *foundDef = NULL;
        ZsilMethod *found = NULL;
        int isCtor = strcmp(name, ".ctor") == 0 || strcmp(name, ".cctor") == 0;
        if (!isCtor || parent->kind == ZSIL_CLASS_INTERPRETED) {
            st = zsil_class_find_method_by_sig(vm, parent, name, retRaw, paramsRaw, paramCount, &foundOwner, &foundDef, &found);
            if (st == ZSIL_OK && found) {
                *outMethod = found;
                return ZSIL_OK;
            }
        }
        if (parent->kind == ZSIL_CLASS_HOST || parent->kind == ZSIL_CLASS_BUILTIN) {
            uint16_t flags = hasThis ? 0x0086 : 0x0016;
            ZsilMethod *nm = zsil_class_add_host_method(vm, parent, name, retRaw, paramsRaw, paramCount, hasThis, genericArity, flags);
            if (!nm) return ZSIL_ERR_MEMORY;
            if (parent->kind == ZSIL_CLASS_BUILTIN) nm->isBuiltin = 1;
            else nm->isHost = 1;
            nm->sigAssembly = assembly;
            *outMethod = nm;
            return ZSIL_OK;
        }
        return ZSIL_ERR_NOT_FOUND;
    }
    return ZSIL_ERR_UNSUPPORTED;
}

ZsilStatus zsil_class_resolve_method_token_inst(ZsilVm *vm, ZsilClass *callerClass, ZsilRtType **callerMethodArgs, int callerMethodArgCount, uint32_t token, ZsilMethodInst **outInst) {
    if (!outInst) return ZSIL_ERR_ARG;
    ZsilMethod *method = NULL;
    ZsilRtType **methodArgs = NULL;
    int argCount = 0;
    ZsilStatus st = zsil_resolve_method_token(vm, callerClass, callerMethodArgs, callerMethodArgCount, token, &method, &methodArgs, &argCount);
    if (st != ZSIL_OK) return st;
    ZsilMethodInst *inst = zsil_method_inst_get(vm, method, methodArgs, argCount);
    if (!inst) return ZSIL_ERR_FORMAT;
    *outInst = inst;
    return ZSIL_OK;
}
