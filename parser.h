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
    REDIR_APPEND,
    REDIR_DUP
};

struct redirection
{
    enum redirection_type type;
    // stream to replace and stream to copy when duplicating a descriptor
    int target_fd;
    int source_fd;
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

enum run_condition
{
    RUN_ALWAYS,
    RUN_IF_SUCCESS,
    RUN_IF_FAILURE
};

// commands joined by pipes all belong to the same pipeline
struct pipeline
{
    struct command *commands;
    size_t command_count;
    int background;
    char *text;
    enum run_condition condition;
};

// pipelines joined by conditional operators belong to one chain
struct command_chain
{
    struct pipeline *pipelines;
    size_t count;
    int background;
    char *text;
};

// chains are separated by semicolons or run as background jobs
struct script
{
    struct command_chain *chains;
    size_t count;
};

struct script *parse_script(const char *line);
void free_script(struct script *script);

#endif
