//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

%define api.pure full
%lex-param {void *scanner}
%parse-param {void *scanner}{lp_module *mod}
%locations

/* Changes to a push parser */
%define api.push-pull push

%define parse.error custom
%define parse.lac full

%{
#include <stdio.h>
#include "driver.h"
#include "errors.h"
#include "parser.h"
#include "scan.h"
#include "tree.h"

void yyerror(YYLTYPE *loc, void *scanner, lp_module *mod, char const *msg);

// Record where a node is in the source
static lp_node *at(lp_node *nd, const YYLTYPE *loc) {
  nd->line = loc->first_line;
  nd->col = loc->first_column;
  nd->endline = loc->last_line;
  return nd;
}
%}

%code requires {
#include "ast.h"
#include "driver.h"
#include "scan_utils.h"
}

%token TK_EOF 0 "EOF"
%token TK_AND 257 "and"
%token TK_BREAK "break"
%token TK_DO "do"
%token TK_ELSE "else"
%token TK_ELSEIF "elseif"
%token TK_END "end"
%token TK_FALSE "false"
%token TK_FOR "for"
%token TK_FUNCTION "function"
%token TK_GOTO "goto"
%token TK_IF "if"
%token TK_IN "in"
%token TK_LOCAL "local"
%token TK_NIL "nil"
%token TK_NOT "not"
%token TK_OR "or"
%token TK_REPEAT "repeat"
%token TK_RETURN "return"
%token TK_THEN "then"
%token TK_TRUE "true"
%token TK_UNTIL "until"
%token TK_WHILE "while"
%token TK_DOT "."
%token TK_CONCAT ".."
%token TK_ELLIPSIS "..."
%token TK_EQ "=="
%token TK_GE ">="
%token TK_LE "<="
%token TK_NE "~="
%token TK_GT ">"
%token TK_LT "<"
%token TK_ASSIGN "="
%token TK_ADD "+"
%token TK_SUB "-"
%token TK_MUL "*"
%token TK_DIV "/"
%token TK_MOD "%"
%token TK_CARAT "^"
%token TK_SEMI ";"
%token TK_COMMA ","
%token TK_HASH "#"
%token TK_COLON ":"
%token TK_DCOLON "::"
%token TK_LCB "{"
%token TK_RCB "}"
%token TK_LPAR "("
%token TK_RPAR ")"
%token TK_LB  "["
%token TK_RB "]"
%token <text> TK_NUMBER "number"
%token <text> TK_NAME "name"
%token <text> TK_STRING "string"
%token TK_BADCHAR "invalid token"
%token NOARG
%type <ast> args block bracket chunk elseifp elseifps exp explist field fields
%type <ast> fieldlist fname funcbody funcname functioncall functiondef ident key
%type <ast> label namelist parlist primary retstat stat statlist tableconstructor
%type <ast> var varlist

%union {
  lexeme text;
  lp_node *ast;
}

%nonassoc NOARG
%nonassoc "("
%left "or"
%left "and"
%left "<" ">" "<=" ">=" "~=" "=="
%right ".."
%left "+" "-"
%left "*" "/" "%"
%left "not" "#"
%right "^"

%start prog

%%

prog: chunk "EOF"   { mod->root = $1; }
    ;

chunk: statlist retstat OSC   { $$ = add_Node(mod->mem, $1, $2); }
     | statlist               { $$ = $1; }
     ;

statlist: %empty              { $$ = at(mk_Nlst(mod->mem, LP_SLST, NULL), &@$); }
        | statlist stat       { $$ = add_Node(mod->mem, $1, $2); }
        | statlist ";"        { $$ = $1; }
        ;

block: chunk   { $$ = $1; }
     ;

stat: varlist "=" explist                                    { $$ = at(mk_Node(mod->mem, LP_ASSN, 2, $1, $3), &@$); }
    | functioncall %prec NOARG                               { $$ = $1; }
    | label                                                  { $$ = $1; }
    | "break"                                                { $$ = at(mk_Word(mod->mem, LP_BRK, "break"), &@$); }
    | "goto" ident                                           { $$ = at(mk_Node(mod->mem, LP_GOTO, 1, $2), &@$); }
    | "do" block "end"                                       { $$ = at(mk_Node(mod->mem, LP_DO, 1, $2), &@$); }
    | "while" exp "do" block "end"                           { $$ = at(mk_Node(mod->mem, LP_WHILE, 2, $2, $4), &@$); }
    | "repeat" block "until" exp                             { $$ = at(mk_Node(mod->mem, LP_REPEAT, 2, $2, $4), &@$); }
    | "if" exp "then" block "end"                            { $$ = at(mk_Node(mod->mem, LP_IF1, 2, $2, $4), &@$); }
    | "if" exp "then" block "else" block "end"               { $$ = at(mk_Node(mod->mem, LP_IF2, 3, $2, $4, $6), &@$); }
    | "if" exp "then" block elseifps "end"                   { $$ = at(mk_Node(mod->mem, LP_IF3, 3, $2, $4, $5), &@$); }
    | "if" exp "then" block elseifps "else" block "end"      { $$ = at(mk_Node(mod->mem, LP_IF4, 4, $2, $4, $5, $7), &@$); }
    | "for" ident "=" exp "," exp "do" block "end"           { $$ = at(mk_Node(mod->mem, LP_FOR1, 4, $2, $4, $6, $8), &@$); }
    | "for" ident "=" exp "," exp "," exp "do" block "end"   { $$ = at(mk_Node(mod->mem, LP_FOR2, 5, $2, $4, $6, $8, $10), &@$); }
    | "for" namelist "in" explist "do" block "end"           { $$ = at(mk_Node(mod->mem, LP_FOR3, 3, $2, $4, $6), &@$); }
    | "function" funcname funcbody                           { $$ = at(mk_Node(mod->mem, LP_FUNC, 2, $2, $3), &@$); }
    | "local" "function" ident funcbody                      { $$ = at(mk_Node(mod->mem, LP_LFUNC, 2, $3, $4), &@$); }
    | "local" namelist                                       { $$ = at(mk_Node(mod->mem, LP_LOCL, 1, $2), &@$); }
    | "local" namelist "=" explist                           { $$ = at(mk_Node(mod->mem, LP_LOCA, 2, $2, $4), &@$); }
    ;

elseifp: "elseif" exp "then" block   { $$ = at(mk_Node(mod->mem, LP_ELIF, 2, $2, $4), &@$); }
       ;

elseifps: elseifp            { $$ = at(mk_Nlst(mod->mem, LP_IFLST, $1), &@$); }
        | elseifps elseifp   { $$ = add_Node(mod->mem, $1, $2); }
        ;

retstat: "return"           { $$ = at(mk_Node(mod->mem, LP_RETN0, 0), &@$); }
       | "return" explist   { $$ = at(mk_Node(mod->mem, LP_RETN1, 1, $2), &@$); }
       ;

label: "::" ident "::"   {  $$ = at(mk_Node(mod->mem, LP_LABL, 1, $2), &@$); }
     ;

funcname: fname             { $$ = $1; }
        | fname ":" ident   { $$ = at(mk_Node(mod->mem, LP_MEMB, 2, $1, $3), &@$); }
        ;

varlist: var               { $$ = at(mk_Nlst(mod->mem, LP_ELST, $1), &@$); }
       | varlist "," var   { $$ = add_Node(mod->mem, $1, $3); }
       ;

var: ident              { $$ = $1; }
   | bracket key        { $$ = at(mk_Node(mod->mem, LP_FC1, 2, $1, $2), &@2); }
   | functioncall key   { $$ = at(mk_Node(mod->mem, LP_FC1, 2, $1, $2), &@2); }
   | var key            { $$ = at(mk_Node(mod->mem, LP_FC1, 2, $1, $2), &@2); }
   ;

key: "[" exp "]"   { $$ = at(mk_Node(mod->mem, LP_KY1, 1, $2), &@$); }
   | "." ident     { $$ = at(mk_Node(mod->mem, LP_KY2, 1, $2), &@$); }
   ;

fname: ident             { $$ = at(mk_Nlst(mod->mem, LP_FLST, $1), &@$); }
     | fname "." ident   { $$ = add_Node(mod->mem, $1, $3); }
     ;

namelist: ident                { $$ = at(mk_Nlst(mod->mem, LP_ELST, $1), &@$); }
        | namelist "," ident   { $$ = add_Node(mod->mem, $1, $3); }
        ;

explist: exp               { $$ = at(mk_Nlst(mod->mem, LP_ELST, $1), &@$); }
       | explist "," exp   { $$ = add_Node(mod->mem, $1, $3); }
       ;

exp: primary                    { $$ = $1; }
   | var %prec NOARG            { $$ = $1; }
   | functioncall %prec NOARG   { $$ = $1; }
   | exp "or" exp               { $$ = at(mk_Bop(mod->mem, "or", $1, $3), &@2); }
   | exp "and" exp              { $$ = at(mk_Bop(mod->mem, "and", $1, $3), &@2); }
   | exp "<" exp                { $$ = at(mk_Bop(mod->mem, "<", $1, $3), &@2); }
   | exp ">" exp                { $$ = at(mk_Bop(mod->mem, ">", $1, $3), &@2); }
   | exp "<=" exp               { $$ = at(mk_Bop(mod->mem, "<=", $1, $3), &@2); }
   | exp ">=" exp               { $$ = at(mk_Bop(mod->mem, ">=", $1, $3), &@2); }
   | exp "~=" exp               { $$ = at(mk_Bop(mod->mem, "~=", $1, $3), &@2); }
   | exp "==" exp               { $$ = at(mk_Bop(mod->mem, "==", $1, $3), &@2); }
   | exp ".." exp               { $$ = at(mk_Bop(mod->mem, "..", $1, $3), &@2); }
   | exp "+" exp                { $$ = at(mk_Bop(mod->mem, "+", $1, $3), &@2); }
   | exp "-" exp                { $$ = at(mk_Bop(mod->mem, "-", $1, $3), &@2); }
   | exp "*" exp                { $$ = at(mk_Bop(mod->mem, "*", $1, $3), &@2); }
   | exp "/" exp                { $$ = at(mk_Bop(mod->mem, "/", $1, $3), &@2); }
   | exp "%" exp                { $$ = at(mk_Bop(mod->mem, "%", $1, $3), &@2); }
   | exp "^" exp                { $$ = at(mk_Bop(mod->mem, "^", $1, $3), &@2); }
   | "not" exp                  { $$ = at(mk_Uop(mod->mem, "not", $2), &@$); }
   | "#" exp                    { $$ = at(mk_Uop(mod->mem, "#", $2), &@$); }
   | "-" exp %prec "not"        { $$ = at(mk_Uop(mod->mem, "-", $2), &@$); }
   ;

primary: "false"               { $$ = at(mk_Word(mod->mem, LP_BOOL, "false"), &@$); }
       | "true"                { $$ = at(mk_Word(mod->mem, LP_BOOL, "true"), &@$); }
       | "nil"                 { $$ = at(mk_Word(mod->mem, LP_BOOL, "nil"), &@$); }
       | "number"              { $$ = at(mk_Atom(mod->mem, LP_NUM, $1.s, $1.len), &@$); }
       | "string"              { $$ = at(mk_Atom(mod->mem, LP_STR, $1.s, $1.len), &@$); }
       | "..."                 { $$ = at(mk_Word(mod->mem, LP_ELLI, "..."), &@$); }
       | functiondef           { $$ = $1; }
       | tableconstructor      { $$ = $1; }
       | bracket %prec NOARG   { $$ = $1; }
       ;

bracket: "(" exp ")"   { $$ = at(mk_Node(mod->mem, LP_BRAK, 1, $2), &@$); }
       ;

functioncall: bracket args                  { $$ = at(mk_Node(mod->mem, LP_FC1, 2, $1, $2), &@2); }
            | bracket ":" ident args        { $$ = at(mk_Node(mod->mem, LP_FC2, 3, $1, $3, $4), &@4); }
            | var args                      { $$ = at(mk_Node(mod->mem, LP_FC1, 2, $1, $2), &@2); }
            | var ":" ident args            { $$ = at(mk_Node(mod->mem, LP_FC2, 3, $1, $3, $4), &@4); }
            | functioncall args             { $$ = at(mk_Node(mod->mem, LP_FC1, 2, $1, $2), &@2); }
            | functioncall ":" ident args   { $$ = at(mk_Node(mod->mem, LP_FC2, 3, $1, $3, $4), &@4); }
            ;

args: "(" ")"            { $$ = at(mk_Node(mod->mem, LP_ARG0, 0), &@$); }
    | "(" explist ")"    { $$ = at(mk_Node(mod->mem, LP_ARG1, 1, $2), &@$); }
    | tableconstructor   { $$ = $1; }
    | "string"           { $$ = at(mk_Atom(mod->mem, LP_STR, $1.s, $1.len), &@$); }
    ;

functiondef: "function" funcbody   { $$ = at(mk_Node(mod->mem, LP_FDEF, 1, $2), &@$); }
           ;

funcbody: "(" ")" block "end"           { $$ = at(mk_Node(mod->mem, LP_FBOD1, 1, $3), &@$); }
        | "(" parlist ")" block "end"   { $$ = at(mk_Node(mod->mem, LP_FBOD2, 2, $2, $4), &@$); }
        ;

parlist: namelist             { $$ = $1; }
       | namelist "," "..."   { $$ = add_Node(mod->mem, $1, at(mk_Word(mod->mem, LP_ELLI, "..."), &@3)); }
       | "..."                { $$ = at(mk_Word(mod->mem, LP_ELLI, "..."), &@$); }
       ;

tableconstructor: "{" "}"             { $$ = at(mk_Node(mod->mem, LP_TBL0, 0), &@$); }
                | "{" fieldlist "}"   { $$ = at(mk_Node(mod->mem, LP_TBL1, 1, $2), &@$); }
                ;

fieldlist: fields            { $$ = $1; }
         | fields fieldsep   { $$ = $1; }
         ;

fields: field                   { $$ = at(mk_Nlst(mod->mem, LP_ELST, $1), &@$); }
      | fields fieldsep field   { $$ = add_Node(mod->mem, $1, $3); }
      ;

field: "[" exp "]" "=" exp   { $$ = at(mk_Node(mod->mem, LP_FLD1, 2, $2, $5), &@$); }
     | ident "=" exp         { $$ = at(mk_Node(mod->mem, LP_FLD2, 2, $1, $3), &@$); }
     | exp                   { $$ = $1; }
     ;

fieldsep: ","   {}
        | ";"   {}
        ;

ident: "name"   { $$ = at(mk_Atom(mod->mem, LP_NAME, $1.s, $1.len), &@$); }
     ;

OSC : %empty {}
    | ";"   {}
    ;

%%

const char *token_text(int tok) {
    return yysymbol_name(YYTRANSLATE(tok));
}

// Only called for errors other than syntax errors, such as lack of memory
void yyerror(YYLTYPE *loc, void *scanner, lp_module *mod, char const *msg) {
    mod_error(mod, loc->first_line, loc->first_column, msg);
}

static int yyreport_syntax_error(const yypcontext_t *ctx, void *scanner, lp_module *mod) {
    yysymbol_kind_t kinds[YYNTOKENS];
    int found = TK_EOF, expected[YYNTOKENS];
    int n = yypcontext_expected_tokens(ctx, kinds, YYNTOKENS);
    YYLTYPE *loc = yypcontext_location(ctx);

    // Bison gives symbols, so find the matching tokens
    for (int i = 0; i < n; i++) {
        expected[i] = TK_EOF;
    }
    for (int tok = TK_AND; tok <= TK_BADCHAR; tok++) {
        if (YYTRANSLATE(tok) == yypcontext_token(ctx)) {
            found = tok;
        }
        for (int i = 0; i < n; i++) {
            if (YYTRANSLATE(tok) == kinds[i]) {
                expected[i] = tok;
            }
        }
    }
    syntax_error(mod, yyget_extra(scanner), loc->first_line, loc->first_column,
                 found, yyget_text(scanner), expected, n);
    return 0;
}
