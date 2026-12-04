#ifndef S3_PARSER_H
#define S3_PARSER_H

#include <stddef.h>

// save the text and a wildcard pattern so quoted wildcards stay literal
struct word
{
    char *text;
    char *pattern;
    int has_glob;
};

enum redirection_type
{
    REDIR_IN,
    REDIR_OUT,
    REDIR_APPEND
};

struct redirection
{
    enum redirection_type type;
    struct word filename;
};

struct script;

// one program with its arguments and file redirects
struct command
{
    struct word *words;
    size_t word_count;
    struct redirection *redirections;
    size_t redirection_count;
    // this points to the inner commands when brackets are used
    struct script *group;
};

// commands joined by pipes all belong to the same pipeline
struct pipeline
{
    struct command *commands;
    size_t command_count;
    int background;
    char *text;
};

// pipelines run in order unless they are marked as background jobs
struct script
{
    struct pipeline *pipelines;
    size_t count;
};

struct script *parse_script(const char *line);
void free_script(struct script *script);

#endif
