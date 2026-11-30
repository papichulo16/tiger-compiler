#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"
#include "table.h"
#include "symbol.h"
#include "absyn.h"
#include "errormsg.h"
#include "parse.h"
#include "prabsyn.h"
#include "types.h"
#include "sem_sym.h"
#include "trans.h"

void* sem_sym_get(S_table symtab, S_symbol name) {
  return S_look(symtab, name);
}

bool sem_sym_is_fun(S_table symtab, S_symbol name) {
  symtab_id_t* id = (symtab_id_t *) sem_sym_get(symtab, name);

  return id ? id->kind == ST_FUN : false;
}

Ty_fieldList sem_sym_params_get(S_table symtab, S_symbol name) {

  symtab_id_t* id = sem_sym_get(symtab, name);

  if (!id)
    return NULL;

  return id->params;
}

Ty_ty sem_sym_type_get(S_table symtab, S_symbol name) {

  symtab_id_t* id = sem_sym_get(symtab, name);

  if (!id)
    return NULL;

  return id->ty;
}

Ty_ty sem_sym_var_get(S_table symtab, S_symbol name) {

  symtab_id_t* id = sem_sym_get(symtab, name);

  return id && id->kind == ST_VAR ? id->ty : NULL;
}

Ty_ty sem_sym_ty_actual(Ty_ty t) {

  while (t && t->kind == Ty_name)
    t = t->u.name.ty;

  return t;
}

Ty_ty handle_ty_sym(S_table symtab, S_symbol ty) {

  char* s = S_name(ty);
  symtab_id_t* id;

  if ((!strcmp(s, "int") || !strcmp(s, "INT")) && strlen(s) == 3)
    return Ty_Int();

  if ((!strcmp(s, "string") || !strcmp(s, "STRING")) && strlen(s) == 6)
    return Ty_String();

  id = sem_sym_get(symtab, ty);

  return id && id->kind == ST_TY ? id->ty : NULL;
}

Ty_ty sem_sym_ty_get(int pos, S_table symtab, S_symbol name) {

  Ty_ty t = handle_ty_sym(symtab, name);

  if (!t)
    EM_semantic_error(pos, "type '%s' does not exist", S_name(name));

  return t;
}

size_t ty_get_sz(int pos, S_table symtab, S_symbol s) {

  symtab_id_t* id = sem_sym_get(symtab, s);
  char* str = S_name(s);

  if ((!strcmp(str, "int") || !strcmp(str, "INT")) && strlen(str) == 3)
    return WORD_SZ;

  if ((!strcmp(str, "string") || !strcmp(str, "STRING")) && strlen(str) == 6)
    return WORD_SZ;

  if (!id)
    return 0;

  if (id->sz == 0)
    EM_semantic_error(pos, "type '%s' not defined before namety definition", S_name(s));

  return id->sz;
}

size_t ty_sz(int pos, S_table symtab, Ty_ty ty) {

  if (!ty)
    return 0;

  if (ty->kind == Ty_name)
    return ty_get_sz(pos, symtab, ty->u.name.sym);

  return WORD_SZ; // int, string (and nil)
}

// horrible horrible horrible solution i know
// im tired
size_t record_sz = 0;

size_t record_sz_get() {

  size_t tmp = record_sz;

  record_sz = 0;
  return tmp;
}

Ty_fieldList handle_ty_record(int pos, S_table symtab, A_fieldList fl) {

  Ty_ty ty;
  Ty_field f;

  if (!fl)
    return NULL;

  ty = handle_ty_sym(symtab, fl->head->typ);

  // may have to handle strings differently in the future
  // all fields are either pointers to another object or a normal field
  record_sz += WORD_SZ;
  // record_sz += (ty == Ty_String() || ty == Ty_Int()) ? WORD_SZ : ty_get_sz(pos, symtab, fl->head->typ);

  if (!ty)
    EM_semantic_error(pos, "record type '%s' does not exist", S_name(fl->head->typ));

  f = Ty_Field(fl->head->name, ty);

  return Ty_FieldList(f, handle_ty_record(pos, symtab, fl->tail));
}

void handle_ty_params(trans_t* t, S_table symtab, A_fieldList fl) {

  if (!fl)
    return;

  if (sem_sym_inuse(symtab, fl->head->name))
    EM_semantic_error(fl->head->pos, "duplicate parameter name '%s'", S_name(fl->head->name));

  sem_sym_var_add(fl->head->pos, t, symtab, fl->head->name, handle_ty_sym(symtab, fl->head->typ), true);

  handle_ty_params(t, symtab, fl->tail);
}

Ty_field fl_field_get(Ty_fieldList fl, S_symbol s) {

  if (!fl)
    return NULL;

  if (!strcmp(S_name(fl->head->name), S_name(s)) &&
      strlen(S_name(fl->head->name)) == strlen(S_name(s)))
    return fl->head;

  return fl_field_get(fl->tail, s);
}

Ty_ty sem_sym_record_ty_get(Ty_ty rec, S_symbol sub) {

  Ty_field f;

  rec = sem_sym_ty_actual(rec);

  if (!rec || rec->kind != Ty_record)
    return NULL;

  return f = fl_field_get(rec->u.record, sub),
         f ? f->ty : NULL;
}

frame_field_t* record_fields_build(A_fieldList fl, size_t off) {

  frame_field_t* f = NULL;

  if (!fl)
    goto end;

  // every field is a word, either the value itself or a pointer to it
  f = frame_field(fl->head->name, off, record_fields_build(fl->tail, off + WORD_SZ));

end:
  return f;
}

bool sem_sym_record_field_off(Ty_ty rec, S_symbol sub, size_t* off) {

  Ty_fieldList fl;
  size_t cur = 0;

  rec = sem_sym_ty_actual(rec);
  fl = rec && rec->kind == Ty_record ? rec->u.record : NULL;

  for (; fl && fl->head->name != sub; fl = fl->tail)
    cur += WORD_SZ;

  if (fl)
    *off = cur;

  return fl != NULL;
}

struct typarse_t {
  Ty_ty t;
  size_t sz;
  frame_field_t* fields;
};

struct typarse_t* parse_ty(trans_t* tr, S_table symtab, A_ty ty) {

  struct typarse_t* tp = calloc(1, sizeof(struct typarse_t));

  if (!tp) {
    fprintf(stderr, "Malloc error");
    exit(-1);
  }

  if (!ty)
    goto end;

  switch (ty->kind) {

    case A_nameTy:

      tp->t = sem_sym_ty_get(ty->pos, symtab, ty->u.name);
      tp->sz += ty_get_sz(ty->pos, symtab, ty->u.name);
      // aliases get their own copy so every frame entry owns its fields
      tp->fields = frame_fields_copy(trans_ty_fields_get(tr, ty->u.name));

      break;

    case A_recordTy:

      record_sz_get(); // dont delete, clear shit solution
      tp->t = Ty_Record(handle_ty_record(ty->pos, symtab, ty->u.record));
      tp->sz = record_sz_get();
      tp->fields = record_fields_build(ty->u.record, 0);
      break;

    case A_arrayTy:

      tp->t = sem_sym_ty_get(ty->pos, symtab, ty->u.array);
      tp->sz += ty_get_sz(ty->pos, symtab, ty->u.array);

      if (tp->t)
        tp->t = Ty_Array(tp->t);

      break;
  }

end:
  return tp;
}

bool sem_sym_ty_eq(Ty_ty t1, Ty_ty t2) {

  t1 = sem_sym_ty_actual(t1);
  t2 = sem_sym_ty_actual(t2);

  if (!t1 || !t2)
    return false;

  if (t1 == t2)
    return true;

  return (t1->kind == Ty_nil && t2->kind == Ty_record) ||
         (t1->kind == Ty_record && t2->kind == Ty_nil);
}

// should return true if current scope is using it
// false if its not, even if it was defined in a parent scope
bool sem_sym_inuse(S_table t, S_symbol sym) { 
  void *k; binder b; int index;

  assert (t);
  k = t->top;

  while (k) {

    index = ((unsigned)k) % TABSIZE;
    b = t->table[index];

    assert(b);

    if (!strcmp(S_name(b->key), "<mark>") && 
        strlen(S_name(b->key)) == strlen("<mark>"))
      return false;

    if (!strcmp(S_name(b->key), S_name(sym)) && 
        strlen(S_name(b->key)) == strlen(S_name(sym)))
      return true;

    k = b->prevtop;
  }

  return false;
}

void sem_sym_var_add(int pos, trans_t* tr, S_table symtab, S_symbol varname, Ty_ty ty, bool param) {

  symtab_id_t* id;

  id = malloc(sizeof(*id));

  id->kind = ST_VAR;
  id->ty = ty;
  id->params = NULL;

  S_enter(symtab, varname, id);

  if (param) 
    trans_add_formal(tr, varname);
  else
    //trans_add_local(tr, varname, ty_sz(pos, symtab, ty));
    trans_add_local(tr, varname, WORD_SZ);
}

void fun_enter(S_table symtab, S_symbol fname, Ty_ty res, Ty_fieldList params) {

  symtab_id_t* id = malloc(sizeof(*id));

  id->kind = ST_FUN;
  id->ty = res;
  id->params = params;

  S_enter(symtab, fname, id);
}

bool sem_sym_fun_add(int pos, S_table symtab, S_symbol fname, S_symbol res, A_fieldList params) {

  Ty_ty t = Ty_Void();

  if (res)
    t = sem_sym_ty_get(pos, symtab, res);

  fun_enter(symtab, fname, t, handle_ty_record(pos, symtab, params));

  return t != NULL;
}

trans_t* sem_sym_fun_scope_begin(trans_t* t, S_table symtab, A_fieldList params) {

  trans_t* tmp = trans_new_link(t);

  S_beginScope(symtab);
  handle_ty_params(tmp, symtab, params);

  return tmp;
}

void sem_sym_ty_dec(S_table symtab, S_symbol tyname) {

  symtab_id_t* id = malloc(sizeof(*id));

  id->kind = ST_TY;
  id->ty = Ty_Name(tyname, NULL);
  id->params = NULL;
  id->sz = 0;

  S_enter(symtab, tyname, id);
}

bool sem_sym_ty_def(trans_t* tr, S_table symtab, S_symbol tyname, A_ty ty) {

  struct typarse_t* tp = parse_ty(tr, symtab, ty);
  symtab_id_t* id = sem_sym_get(symtab, tyname);
  bool ok;

  id->ty->u.name.ty = tp->t;
  id->sz = tp->sz;

  // always added, even with no fields, so it shadows outer types of the same name
  trans_add_ty(tr, tyname, tp->fields);

  ok = tp->t != NULL;
  free(tp);

  return ok;
}

bool sem_sym_ty_cycle_chk(int pos, S_table symtab, S_symbol tyname) {

  Ty_ty start = sem_sym_type_get(symtab, tyname);
  Ty_ty slow = start;
  Ty_ty fast = start;
  bool cyclic = false;

  while (!cyclic && fast && fast->kind == Ty_name &&
         fast->u.name.ty && fast->u.name.ty->kind == Ty_name) {

    slow = slow->u.name.ty;
    fast = fast->u.name.ty->u.name.ty;
    cyclic = slow == fast;
  }

  if (cyclic) {

    EM_semantic_error(pos, "type '%s' is recursive without a record or array", S_name(tyname));
    start->u.name.ty = NULL;
  }

  return cyclic;
}

Ty_fieldList std_param(Ty_ty ty, Ty_fieldList rest) {
  return Ty_FieldList(Ty_Field(S_Symbol("_"), ty), rest);
}

void sem_sym_std_add(S_table symtab) {

  Ty_ty i = Ty_Int();
  Ty_ty s = Ty_String();
  Ty_ty v = Ty_Void();

  fun_enter(symtab, S_Symbol("print"), v, std_param(s, NULL));
  fun_enter(symtab, S_Symbol("print_int"), v, std_param(i, NULL));
  fun_enter(symtab, S_Symbol("flush"), v, NULL);
  fun_enter(symtab, S_Symbol("getchar"), s, NULL);
  fun_enter(symtab, S_Symbol("ord"), i, std_param(s, NULL));
  fun_enter(symtab, S_Symbol("chr"), s, std_param(i, NULL));
  fun_enter(symtab, S_Symbol("size"), i, std_param(s, NULL));
  fun_enter(symtab, S_Symbol("substring"), s, std_param(s, std_param(i, std_param(i, NULL))));
  fun_enter(symtab, S_Symbol("concat"), s, std_param(s, std_param(s, NULL)));
  fun_enter(symtab, S_Symbol("not"), i, std_param(i, NULL));
  fun_enter(symtab, S_Symbol("exit"), v, std_param(i, NULL));
}
