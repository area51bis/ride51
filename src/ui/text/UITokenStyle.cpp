#include "ui/text/UITokenStyle.h"

/* Each kind's role and badge, in the order of UITokenKind. */
static const struct {
    UIRole   role;
    uint32_t badge;
} STYLES[UI_TOKEN_KIND_COUNT] = {
    { UI_ROLE_EDITOR_FG, 0 },              /* TEXT */
    { UI_ROLE_SYNTAX_KEYWORD, 'k' },       /* KEYWORD */
    { UI_ROLE_SYNTAX_TYPE, 'T' },          /* TYPE */
    { UI_ROLE_SYNTAX_COMMENT, 0 },         /* COMMENT */
    { UI_ROLE_SYNTAX_STRING, 0 },          /* STRING */
    { UI_ROLE_SYNTAX_NUMBER, 0 },          /* NUMBER */
    { UI_ROLE_SYNTAX_PREPROCESSOR, 0 },    /* PREPROCESSOR */
    { UI_ROLE_SYNTAX_DIRECTIVE, 'd' },     /* DIRECTIVE */
    { UI_ROLE_SYNTAX_REGISTER, 'r' },      /* REGISTER */
    { UI_ROLE_SYNTAX_LABEL, 'l' },         /* LABEL */
    { UI_ROLE_SYNTAX_OPERATOR, 0 },        /* OPERATOR */
    { UI_ROLE_SYNTAX_FUNCTION, 'f' },      /* FUNCTION */
    { UI_ROLE_SYNTAX_CONSTANT, 'c' },      /* CONSTANT */
    { UI_ROLE_SYNTAX_FIELD, 'm' },         /* FIELD */
    { UI_ROLE_SYNTAX_ESCAPE, 0 },          /* ESCAPE */
    { UI_ROLE_EDITOR_FG, 0 },              /* NAME */
    { UI_ROLE_SYNTAX_MACRO, '#' },         /* MACRO */
    { UI_ROLE_SYNTAX_PARAMETER, 'p' },     /* PARAMETER */
    { UI_ROLE_SYNTAX_LOCAL, 'v' },         /* LOCAL */
    { UI_ROLE_SYNTAX_GLOBAL, 'g' },        /* GLOBAL */
};

UIRole UITokenStyle::role(UITokenKind kind)
{
    return STYLES[kind].role;
}

uint32_t UITokenStyle::badge(UITokenKind kind)
{
    return STYLES[kind].badge;
}
