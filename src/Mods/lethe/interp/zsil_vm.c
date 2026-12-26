#include "zsil_internal.h"
#include "zsil_shims.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ZsilVm *zsil_vm_create(const ZsilHost *host) {
    ZsilVm *vm = (ZsilVm *)calloc(1, sizeof(ZsilVm));
    if (!vm) return NULL;
    if (host) {
        vm->host = *host;
        vm->hasHost = (host->resolve_type != NULL || host->invoke_method != NULL || host->new_object != NULL || host->new_array != NULL);
    }
    vm->maxDepth = 512;
    vm->stepBudget = 0;
    return vm;
}

void zsil_vm_destroy(ZsilVm *vm) {
    if (!vm) return;
    for (ZsilAssembly *a = vm->assemblies; a; a = a->next) {
        zsil_meta_free(&a->meta);
    }
    ZsilArenaBlock *b = vm->arena;
    while (b) {
        ZsilArenaBlock *next = b->next;
        free(b);
        b = next;
    }
    free(vm);
}

void zsil_vm_set_arena(ZsilVm *vm, void *arena) {
    if (vm) vm->externalArena = arena;
}

static ZsilStatus invoke_result(ZsilVm *vm, ZsilStatus st, ZsilValue *outThrown) {
    if (st == ZSIL_ERR_THROWN) {
        if (outThrown) {
            *outThrown = vm->thrown;
        }
        vm->hasThrown = 0;
    }
    return st;
}

ZsilStatus zsil_vm_invoke(ZsilVm *vm, ZsilMethod *method, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilValue *outThrown) {
    if (!vm || !method) return ZSIL_ERR_ARG;
    ZsilMethodInst *inst = zsil_method_inst_get(vm, method, NULL, 0);
    if (!inst) return ZSIL_ERR_FORMAT;
    ZsilStatus st = zsil_exec_method(vm, inst, thisVal, args, argc, outRet);
    return invoke_result(vm, st, outThrown);
}

ZsilStatus zsil_class_find_method(ZsilClass *cls, const char *name, int paramCount, ZsilMethod **outMethod) {
    if (!cls || !cls->vm || !name) return ZSIL_ERR_ARG;
    return zsil_class_find_method_vm(cls->vm, cls, name, paramCount, outMethod);
}

ZsilStatus zsil_class_get_methods(ZsilClass *cls, ZsilMethod ***outMethods, uint32_t *outCount) {
    if (!cls || !cls->vm || !outMethods || !outCount) return ZSIL_ERR_ARG;
    if (!zsil_class_ensure_methods(cls->vm, cls)) return ZSIL_ERR_FORMAT;
    *outMethods = cls->methods;
    *outCount = cls->methodCount;
    return ZSIL_OK;
}

ZsilStatus zsil_vm_invoke_named(ZsilVm *vm, ZsilClass *cls, const char *name, int paramCount, const ZsilValue *args, int argc, ZsilValue *outRet, ZsilValue *outThrown) {
    if (!vm || !cls || !name) return ZSIL_ERR_ARG;
    ZsilStatus st = zsil_ensure_cctor(vm, cls);
    if (st != ZSIL_OK) return invoke_result(vm, st, outThrown);
    ZsilMethod *method = NULL;
    st = zsil_class_find_method_vm(vm, cls, name, paramCount, &method);
    if (st != ZSIL_OK) return st;
    return zsil_vm_invoke(vm, method, NULL, args, argc, outRet, outThrown);
}

ZsilStatus zsil_vm_new_object(ZsilVm *vm, ZsilClass *cls, ZsilValue *out) {
    if (!vm || !cls || !out) return ZSIL_ERR_ARG;
    return zsil_new_object_for_class(vm, cls, out);
}

ZsilStatus zsil_vm_set_static_int32(ZsilVm *vm, ZsilClass *cls, const char *name, int32_t value) {
    if (!vm || !cls || !name) return ZSIL_ERR_ARG;
    ZsilField *field = NULL;
    ZsilStatus st = zsil_class_find_field(vm, cls, name, &field);
    if (st != ZSIL_OK) return st;
    if (!field->isStatic) return ZSIL_ERR_ARG;
    ZsilRtType *rt = field->type ? field->type : zsil_rt_primitive(vm, 0x08);
    if (!field->type) {
        field->type = rt;
        field->resolved = 1;
    }
    ZsilValue v;
    memset(&v, 0, sizeof(v));
    v.kind = ZSIL_V_I4;
    v.v.i = value;
    if (field->isHost) {
        if (!vm->hasHost || !vm->host.field_set) return ZSIL_ERR_HOST;
        return vm->host.field_set(vm->host.user, field->hostHandle, NULL, NULL, &v);
    }
    if (field->isBuiltin || !field->owner || field->owner->kind != ZSIL_CLASS_INTERPRETED) return ZSIL_ERR_UNSUPPORTED;
    if (zsil_ensure_cctor(vm, field->owner) != ZSIL_OK) return ZSIL_ERR_THROWN;
    uint8_t *addr = field->owner->staticData + field->offset;
    return zsil_value_to_address(vm, rt, &v, addr);
}

ZsilStatus zsil_vm_get_static_int32(ZsilVm *vm, ZsilClass *cls, const char *name, int32_t *outValue) {
    if (!vm || !cls || !name || !outValue) return ZSIL_ERR_ARG;
    ZsilField *field = NULL;
    ZsilStatus st = zsil_class_find_field(vm, cls, name, &field);
    if (st != ZSIL_OK) return st;
    if (!field->isStatic) return ZSIL_ERR_ARG;
    if (field->isHost) {
        if (!vm->hasHost || !vm->host.field_get) return ZSIL_ERR_HOST;
        ZsilValue v;
        st = vm->host.field_get(vm->host.user, field->hostHandle, NULL, NULL, &v);
        if (st != ZSIL_OK) return st;
        *outValue = (int32_t)zsil_value_as_i64(&v);
        return ZSIL_OK;
    }
    if (field->isBuiltin || !field->owner || field->owner->kind != ZSIL_CLASS_INTERPRETED) return ZSIL_ERR_UNSUPPORTED;
    if (zsil_ensure_cctor(vm, field->owner) != ZSIL_OK) return ZSIL_ERR_THROWN;
    ZsilRtType *rt = field->type ? field->type : zsil_rt_primitive(vm, 0x08);
    uint8_t *addr = field->owner->staticData + field->offset;
    ZsilValue v;
    st = zsil_value_from_address(vm, rt, addr, &v);
    if (st != ZSIL_OK) return st;
    *outValue = (int32_t)zsil_value_as_i64(&v);
    return ZSIL_OK;
}

ZsilStatus zsil_host_invoke(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    if (!vm || !inst || !inst->method) return ZSIL_ERR_ARG;
    if (!vm->hasHost || !vm->host.invoke_method) {
        zsil_set_error(vm, "host invoke_method unavailable for %s", inst->method->name ? inst->method->name : "?");
        return ZSIL_ERR_HOST;
    }
    ZsilMethod *method = inst->method;
    ZsilHostSig sig;
    ZsilStatus st = zsil_class_build_host_sig(vm, method, &sig);
    if (st != ZSIL_OK) return st;
    void *handle = method->hostHandle;
    if (!handle) {
        ZsilClass *owner = method->owner;
        if (!owner || owner->kind != ZSIL_CLASS_HOST || !owner->hostHandle) {
            zsil_set_error(vm, "method not available in IL2CPP: %s.%s/%d", owner && owner->typeName ? owner->typeName : "?", method->name ? method->name : "?", inst->paramCount);
            return ZSIL_ERR_NOT_FOUND;
        }
        if (!vm->host.resolve_method) return ZSIL_ERR_HOST;
        st = vm->host.resolve_method(vm->host.user, owner->hostHandle, method->name, &sig, &handle);
        if (st != ZSIL_OK || !handle) {
            zsil_set_error(vm, "host method not found: %s.%s/%d", owner->typeName ? owner->typeName : "?", method->name ? method->name : "?", inst->paramCount);
            return st != ZSIL_OK ? st : ZSIL_ERR_NOT_FOUND;
        }
        method->hostHandle = handle;
    }
    if (inst->methodArgCount > 0) {
        if (!vm->host.inflate_method) return ZSIL_ERR_HOST;
        void *argHandles[32];
        if (inst->methodArgCount > 32) return ZSIL_ERR_UNSUPPORTED;
        for (int i = 0; i < inst->methodArgCount; i++) {
            void *h = NULL;
            if (!zsil_rt_host_class_for_arg(vm, inst->methodArgs[i], &h) || !h) return ZSIL_ERR_FORMAT;
            argHandles[i] = h;
        }
        void *inflated = NULL;
        st = vm->host.inflate_method(vm->host.user, handle, argHandles, inst->methodArgCount, &inflated);
        if (st != ZSIL_OK || !inflated) return st != ZSIL_OK ? st : ZSIL_ERR_FORMAT;
        handle = inflated;
    }
    ZsilValue thrown;
    memset(&thrown, 0, sizeof(thrown));
    if (outRet) memset(outRet, 0, sizeof(*outRet));
    st = vm->host.invoke_method(vm->host.user, handle, thisVal, args, argc, outRet, &thrown);
    if (st == ZSIL_ERR_THROWN) {
        vm->thrown = thrown;
        vm->hasThrown = 1;
    }
    return st;
}

ZsilStatus zsil_dispatch_virtual(ZsilVm *vm, ZsilMethodInst *baseInst, const ZsilValue *thisVal, ZsilMethodInst **outInst) {
    if (!vm || !baseInst || !outInst) return ZSIL_ERR_ARG;
    *outInst = baseInst;
    ZsilMethod *baseMethod = baseInst->method;
    if (!baseMethod) return ZSIL_OK;
    if (!thisVal || zsil_is_null(thisVal)) return ZSIL_OK;
    if (!(baseMethod->flags & 0x0040)) return ZSIL_OK;
    ZsilClass *actual = zsil_class_of_value(vm, thisVal);
    if (!actual) return ZSIL_OK;
    ZsilStatus st = zsil_class_ensure_info(vm, actual);
    if (st != ZSIL_OK) return ZSIL_OK;
    ZsilType *retRaw = baseMethod->returnTypeRaw;
    ZsilType **paramRaw = baseMethod->paramTypesRaw;
    int paramCount = baseMethod->paramCount;
    if (baseMethod->def) {
        if (zsil_method_def_parse(vm, baseMethod->def) != ZSIL_OK) return ZSIL_OK;
        retRaw = baseMethod->def->returnType;
        paramRaw = baseMethod->def->paramTypes;
        paramCount = baseMethod->def->paramCount;
    }
    ZsilClass *foundOwner = NULL;
    ZsilMethodDef *foundDef = NULL;
    ZsilMethod *found = NULL;
    st = zsil_class_find_method_by_sig(vm, actual, baseMethod->name, retRaw, paramRaw, paramCount, &foundOwner, &foundDef, &found);
    if (st != ZSIL_OK || !found) {
        st = zsil_class_find_method_vm(vm, actual, baseMethod->name, paramCount, &found);
        if (st != ZSIL_OK) found = NULL;
    }
    if (found && found != baseMethod) {
        ZsilMethodInst *inst = zsil_method_inst_get(vm, found, baseInst->methodArgs, baseInst->methodArgCount);
        if (!inst) return ZSIL_ERR_FORMAT;
        *outInst = inst;
    }
    return ZSIL_OK;
}

ZsilStatus zsil_invoke_delegate(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    if (!vm || !inst || !inst->method) return ZSIL_ERR_ARG;
    ZsilMethod *method = inst->method;
    const char *name = method->name ? method->name : "";
    ZsilClass *owner = method->owner;
    if (!thisVal || thisVal->kind != ZSIL_V_OBJ || !thisVal->v.p) {
        return zsil_throw_builtin(vm, "System.NullReferenceException", "delegate is null");
    }
    ZsilManagedObject *obj = (ZsilManagedObject *)thisVal->v.p;
    if (obj->kind != ZSIL_MOBJ_DELEGATE) return ZSIL_ERR_FORMAT;
    ZsilDelegateRecord *rec = (ZsilDelegateRecord *)obj->data;
    if (strcmp(name, ".ctor") == 0) {
        if (argc < 2) return ZSIL_ERR_FORMAT;
        zsil_value_copy(vm, &rec->target, &args[0]);
        if (args[1].kind == ZSIL_V_FNPTR) {
            zsil_value_copy(vm, &rec->fnptr, &args[1]);
        } else {
            memset(&rec->fnptr, 0, sizeof(rec->fnptr));
            rec->fnptr.kind = ZSIL_V_FNPTR;
            rec->fnptr.v.p = zsil_fnptr_from_value(&args[1]);
            rec->fnptr.size = 8;
        }
        return ZSIL_OK;
    }
    if (strcmp(name, "Invoke") == 0) {
        ZsilFnPtr *fp = (ZsilFnPtr *)zsil_fnptr_from_value(&rec->fnptr);
        if (!fp) return zsil_throw_builtin(vm, "System.NullReferenceException", "delegate target is null");
        if (fp->token == 0 && fp->inst == NULL) return ZSIL_ERR_FORMAT;
        ZsilMethodInst *targetInst = fp->inst;
        int targetHasThis = targetInst && targetInst->method ? targetInst->method->hasThis : 0;
        const ZsilValue *targetThis = NULL;
        if (!zsil_is_null(&rec->target)) targetThis = &rec->target;
        if (fp->isVirtual && targetThis && targetInst) {
            ZsilMethodInst *virtInst = NULL;
            ZsilStatus st = zsil_dispatch_virtual(vm, targetInst, targetThis, &virtInst);
            if (st != ZSIL_OK) return st;
            targetInst = virtInst;
        }
        if (targetHasThis && !targetThis) {
            return zsil_throw_builtin(vm, "System.NullReferenceException", "instance delegate has no target");
        }
        return zsil_exec_method(vm, targetInst, targetHasThis ? targetThis : NULL, args, argc, outRet);
    }
    (void)owner;
    return ZSIL_ERR_UNSUPPORTED;
}

ZsilStatus zsil_invoke_method_value(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    return zsil_exec_method(vm, inst, thisVal, args, argc, outRet);
}

ZsilStatus zsil_exec_method(ZsilVm *vm, ZsilMethodInst *inst, const ZsilValue *thisVal, const ZsilValue *args, int argc, ZsilValue *outRet) {
    if (!vm || !inst || !inst->method) return ZSIL_ERR_ARG;
    if (inst->state != 2) {
        ZsilStatus rst = zsil_method_inst_resolve_full(vm, inst);
        if (rst != ZSIL_OK) return rst;
    }
    if (vm->depth >= vm->maxDepth) {
        return zsil_throw_builtin(vm, "System.StackOverflowException", "call depth exceeded");
    }
    if (vm->stepBudget > 0 && vm->steps >= vm->stepBudget) {
        zsil_set_error(vm, "instruction budget exceeded");
        return ZSIL_ERR_INTERNAL;
    }
    ZsilMethod *method = inst->method;
    ZsilClass *owner = method->owner;
    if (owner && owner->kind == ZSIL_CLASS_INTERPRETED && method->def && method->name && strcmp(method->name, ".cctor") != 0) {
        ZsilStatus cst = zsil_ensure_cctor(vm, owner);
        if (cst != ZSIL_OK) return cst;
    }
    vm->depth++;
    vm->steps++;
    ZsilStatus st = ZSIL_OK;
    ZsilStatus shimStatus = ZSIL_OK;
    if (owner && owner->isDelegate && owner->kind != ZSIL_CLASS_HOST) {
        st = zsil_invoke_delegate(vm, inst, thisVal, args, argc, outRet);
    } else if (zsil_shim_invoke(vm, inst, thisVal, args, argc, outRet, &shimStatus)) {
        st = shimStatus;
    } else if (method->isHost) {
        if (thisVal && thisVal->kind == ZSIL_V_OBJ && thisVal->v.p) {
            int handled = 0;
            ZsilStatus bst = zsil_builtin_invoke(vm, inst, thisVal, args, argc, outRet, &handled);
            if (handled) {
                st = bst;
            } else {
                zsil_set_error(vm, "cannot call IL2CPP method %s.%s on an interpreter object", owner && owner->typeName ? owner->typeName : "?", method->name ? method->name : "?");
                st = ZSIL_ERR_UNSUPPORTED;
            }
        } else {
            st = zsil_host_invoke(vm, inst, thisVal, args, argc, outRet);
            if (st == ZSIL_ERR_NOT_FOUND || st == ZSIL_ERR_HOST) {
                int handled = 0;
                ZsilStatus bst = zsil_builtin_invoke(vm, inst, thisVal, args, argc, outRet, &handled);
                if (handled && bst == ZSIL_OK) {
                    vm->error[0] = 0;
                    st = ZSIL_OK;
                }
            }
        }
    } else if (method->isBuiltin || (owner && owner->kind == ZSIL_CLASS_BUILTIN)) {
        int handled = 0;
        st = zsil_builtin_invoke(vm, inst, thisVal, args, argc, outRet, &handled);
        if (!handled && st == ZSIL_OK) {
            zsil_set_error(vm, "unsupported builtin method %s.%s", owner ? owner->typeName : "?", method->name ? method->name : "?");
            st = ZSIL_ERR_UNSUPPORTED;
        }
    } else if (method->def) {
        st = zsil_method_def_body(vm, method->def);
        if (st == ZSIL_OK) {
            if (method->def->rva == 0) {
                zsil_set_error(vm, "method %s has no IL body", method->name ? method->name : "?");
                st = ZSIL_ERR_UNSUPPORTED;
            } else {
                st = zsil_exec_enter(vm, inst, thisVal, args, argc, outRet);
            }
        }
    } else {
        zsil_set_error(vm, "unresolved method %s", method->name ? method->name : "?");
        st = ZSIL_ERR_UNSUPPORTED;
    }
    vm->depth--;
    return st;
}
