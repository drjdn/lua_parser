/*
 The MIT License

 Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>
*/

%{
#include "parser.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

// Read as much as fits.  The default is at most 8 KB at a time, and as the start of a token
// is copied before each read, that takes quadratic time for a long string
#define YY_READ_BUF_SIZE INT_MAX

// The default exits the whole program.  This is only for lack of memory, and the call to
// yy_fatal_error, which is never reached, is so that it isn't unused
#define YY_FATAL_ERROR(msg) \
    { out_of_memory(yyget_extra(yyscanner)->mem); yy_fatal_error(msg, yyscanner); }

// The default exits the whole program if there is a read error
#define YY_INPUT(buf, result, max_size) \
    { result = read_src(yyextra, yyin, buf, max_size); }

#define YY_USER_ACTION \
    { \
       /* Long strings and comments are matched in pieces */ \
       if (YY_MORE_ADJ == 0 && YY_START != LCOMMENT) { \
         yylloc->first_line = sdt->line; \
         yylloc->first_column = sdt->col; \
       } \
       advance(sdt, yytext+YY_MORE_ADJ, yyleng-YY_MORE_ADJ); \
       yylloc->last_line = sdt->line; \
       yylloc->last_column = sdt->col; \
    }
%}

%option reentrant bison-bridge bison-locations
%option noyywrap nounput noinput noyyrealloc
%option extra-type="sdata *"
                        
bom    \xEF\xBB\xBF
utf8   [\xC2-\xF4][\x80-\xBF]+
ws     [ \t\v\f\a]+
name   [_a-zA-Z][_a-zA-Z0-9]*
int    [0-9]+
hexd   [0-9a-fA-F]
hex    0[Xx]({hexd}+[.]?{hexd}*|[.]{hexd}+)([Pp][+-]?{int})?
exp    [Ee][+-]?{int}
dec    {int}|{int}[.]{int}|[.]{int}|{int}[.]                        
flt    {dec}{exp}?
bin    0[Bb][01]+
llu    [Ll][Ll]|[Ll][Ll][Uu]|[Uu][Ll][Ll]
int64  ({int}|0[Xx]{hexd}+|{bin}){llu}
num    {hex}|{flt}|{bin}|{int64}|({hex}|{flt}|{bin})[Ii]
eol    [\n\r]
sep    =*
esc    \\(.|\n|\r\n|\n\r|z[ \t\v\f\r\n]*)
dqs    \"([^"\\\n\r]|{esc})*
sqs    '([^'\\\n\r]|{esc})*

%x LSTRING
%x COMMENT
%x LCOMMENT

%%
%{
  sdata *sdt = yyextra;
%}

^{bom}         { if (yylloc->first_line != 1) { BADTOK } sdt->col=1; }
^{bom}#[^\n\r]*  { if (yylloc->first_line != 1) { BADTOK }
                 start_comment(sdt->cm, yylloc->first_line, 1);
                 add_comment(sdt->cm, yytext+3, yyleng-3, sdt->line); }
^#[^\n\r]*     { if (yylloc->first_line != 1 || sdt->no_shebang) {
                   sdt->pos-=yyleng-1; yyless(1); sdt->col=2; return TK_HASH;
                 }
                 start_comment(sdt->cm, yylloc->first_line, 1); COMTEXT }
{name}         { SETTEXT return checkKw(yytext); }
{num}          { SETTEXT return TK_NUMBER; }
({num})[_a-zA-Z0-9.]+   { BAD("malformed number '%s'") }
"--["{sep}"["  { sdt->lcmi=yyleng-2; BEGIN(LCOMMENT);
                 start_comment(sdt->cm, yylloc->first_line, 0); COMTEXT }
"["{sep}"["    { sdt->lcmi=yyleng; yymore(); BEGIN(LSTRING); }
"--"           { BEGIN(COMMENT);
                 start_comment(sdt->cm, yylloc->first_line, 1); COMTEXT }
{ws}           {}
{dqs}\"        { QSTR }
{sqs}'         { QSTR }
{dqs}          { QSTRBAD }
{sqs}          { QSTRBAD }
"..."          { return TK_ELLIPSIS; }
".."           { return TK_CONCAT; }
"."            { return TK_DOT; }
"=="           { return TK_EQ; }
">="           { return TK_GE; }
"<="           { return TK_LE; }
"~="           { return TK_NE; }
">"            { return TK_GT; }
"<"            { return TK_LT; }
"="            { return TK_ASSIGN; }
"+"            { return TK_ADD; }
"-"            { return TK_SUB; }
"*"            { return TK_MUL; }
"/"            { return TK_DIV; }
"%"            { return TK_MOD; }
"^"            { return TK_CARAT; }
";"            { return TK_SEMI; }
","            { return TK_COMMA; }
"#"            { return TK_HASH; }
"::"           { return TK_DCOLON; }
":"            { return TK_COLON; }
"{"            { return TK_LCB; }
"}"            { return TK_RCB; }
"("            { return TK_LPAR; }
")"            { return TK_RPAR; }
"["            { return TK_LB; }
"]"            { return TK_RB; }  
{eol}          {}
<INITIAL,COMMENT><<EOF>>   { return TK_EOF; }
"!="           { BAD("unexpected '!=' (use '~=')") }
{utf8}         { BADTOK }
[[:cntrl:]]    { BAD("unexpected control character") }
.              { BADTOK }


<COMMENT>
{
  {eol}      { BEGIN(0); }
  [^\n\r]+   { COMTEXT }
}

<LCOMMENT>
{
  "]"{sep}"]"   { LCOM }
  {eol}         { COMTEXT }
  [^\]\n\r]+    { COMTEXT }
  "]"           { COMTEXT }
  <<EOF>>       { BAD("unfinished comment") }
}

<LSTRING>
{
  "]"{sep}"]"   { LSTR }
  {eol}         { yymore(); }
  [^\]\n\r]+    { yymore(); }
  "]"           { yymore(); }
  <<EOF>>       { BAD("unfinished long string") }
}

%%

// Used for the buffer.  flex forgets the old one if this fails, so free it here
void *yyrealloc(void *old, yy_size_t size, yyscan_t yyscanner) {
  (void) yyscanner;
  void *res = realloc(old, size);
  if (res == NULL) {
    free(old);
  }
  return res;
}
