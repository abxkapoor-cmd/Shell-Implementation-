#define _POSIX_C_SOURCE 200809L
#include "s3.h"
#include "parser.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

enum token_type
{
    TOK_WORD,
    TOK_IN,
    TOK_OUT,
    TOK_APPEND,
    TOK_PIPE,
    TOK_SEMI,
    TOK_BACKGROUND,
    TOK_OPEN,
    TOK_CLOSE,
    TOK_END
};

struct token
{
    enum token_type type;
    struct word word;
    size_t start;
    size_t end;
};

struct parser
{
    struct token *tokens;
    size_t count;
    size_t position;
    const char *line;
    int failed;
};

// release both versions of a word
static void free_word(struct word *word)
{
    free(word->text);
    free(word->pattern);
}

// grow an array and copy the new item into the extra space
static int append_item(void **items, size_t *count, size_t size, const void *item)
{
    void *new_items = realloc(*items, (*count + 1) * size);
    if (new_items == NULL)
    {
        perror("s3: allocation");
        return 0;
    }
    *items = new_items;
    memcpy((char *)new_items + *count * size, item, size);
    (*count)++;
    return 1;
}

// show the first parsing error and mark the line as invalid
static void syntax_error(struct parser *parser, const char *message)
{
    if (!parser->failed)
    {
        fprintf(stderr, "s3: %s\n", message);
    }
    parser->failed = 1;
}

// check whether this character separates commands or redirects a stream
static int is_operator(char c)
{
    if (c == '\0')
    {
        return 0;
    }
    return strchr("<>|;&()", c) != NULL;
}

// add the character and keep quoted wildcards literal
static void add_character(char *text, size_t *length, char *pattern, size_t *pattern_length, char c,
                          int literal, int *has_glob)
{
    text[*length] = c;
    (*length)++;
    if ((literal && strchr("*?[]\\", c)) || c == '\\')
    {
        pattern[*pattern_length] = '\\';
        (*pattern_length)++;
    }
    pattern[*pattern_length] = c;
    (*pattern_length)++;
    if (!literal && strchr("*?[", c))
    {
        *has_glob = 1;
    }
}

// split the line into words and operators while keeping track of quotes
static int tokenize(struct parser *parser)
{
    const char *line = parser->line;
    size_t i = 0;
    while (line[i] != '\0')
    {
        if (isspace((unsigned char)line[i]))
        {
            i++;
            continue;
        }
        struct token token = {0};
        token.start = i;
        if (is_operator(line[i]))
        {
            char c = line[i];
            i++;
            if ((c == '|' && line[i] == '|') || (c == '&' && line[i] == '&'))
            {
                syntax_error(parser, "conditional operators are not supported");
                return 0;
            }
            switch (c)
            {
            case '<':
                token.type = TOK_IN;
                break;
            case '>':
                token.type = TOK_OUT;
                if (line[i] == '>')
                {
                    token.type = TOK_APPEND;
                    i++;
                }
                break;
            case '|':
                token.type = TOK_PIPE;
                break;
            case ';':
                token.type = TOK_SEMI;
                break;
            case '&':
                token.type = TOK_BACKGROUND;
                break;
            case '(':
                token.type = TOK_OPEN;
                break;
            default:
                token.type = TOK_CLOSE;
                break;
            }
        }
        else
        {
            // text is the word to send to the program
            // pattern keeps track of which wildcards were quoted
            char text[MAX_LINE + 1];
            char pattern[2 * MAX_LINE + 1];
            size_t length = 0;
            size_t pattern_length = 0;
            char quote = '\0';
            token.type = TOK_WORD;
            while (line[i])
            {
                char c = line[i];
                if (quote == '\0' && (isspace((unsigned char)c) || is_operator(c)))
                {
                    break;
                }
                i++;
                // quote marks change how we read the word but are not copied into it
                if (quote == '\0' && (c == '\'' || c == '"'))
                {
                    quote = c;
                }
                else if (quote != '\0' && c == quote)
                {
                    quote = '\0';
                }
                else if (c == '\\' && quote != '\'')
                {
                    if (line[i] == '\0')
                    {
                        syntax_error(parser, "unfinished escape");
                        return 0;
                    }
                    if (quote == '"' && line[i] != '"' && line[i] != '\\' && line[i] != '$' &&
                        line[i] != '`')
                    {
                        add_character(text, &length, pattern, &pattern_length, c, 1,
                                      &token.word.has_glob);
                    }
                    else
                    {
                        add_character(text, &length, pattern, &pattern_length, line[i], 1,
                                      &token.word.has_glob);
                        i++;
                    }
                }
                else
                {
                    add_character(text, &length, pattern, &pattern_length, c, quote != '\0',
                                  &token.word.has_glob);
                }
            }
            if (quote != '\0')
            {
                syntax_error(parser, "unmatched quote");
                return 0;
            }
            text[length] = '\0';
            pattern[pattern_length] = '\0';
            token.word.text = strdup(text);
            token.word.pattern = strdup(pattern);
            if (token.word.text == NULL || token.word.pattern == NULL)
            {
                free_word(&token.word);
                perror("s3: allocation");
                parser->failed = 1;
                return 0;
            }
        }
        token.end = i;
        if (!append_item((void **)&parser->tokens, &parser->count, sizeof(token), &token))
        {
            free_word(&token.word);
            parser->failed = 1;
            return 0;
        }
    }
    struct token end = {.type = TOK_END, .start = i, .end = i};
    if (!append_item((void **)&parser->tokens, &parser->count, sizeof(end), &end))
    {
        parser->failed = 1;
        return 0;
    }
    return 1;
}

// release the words and redirects belonging to one command
static void free_command(struct command *command)
{
    for (size_t i = 0; i < command->word_count; i++)
    {
        free_word(&command->words[i]);
    }
    for (size_t i = 0; i < command->redirection_count; i++)
    {
        free_word(&command->redirections[i].filename);
    }
    free(command->words);
    free(command->redirections);
    free_script(command->group);
}

// release every command in this pipeline
static void free_pipeline(struct pipeline *pipeline)
{
    for (size_t i = 0; i < pipeline->command_count; i++)
    {
        free_command(&pipeline->commands[i]);
    }
    free(pipeline->commands);
    free(pipeline->text);
}

// release the whole parsed command line including nested groups
void free_script(struct script *script)
{
    if (script == NULL)
    {
        return;
    }
    for (size_t i = 0; i < script->count; i++)
    {
        free_pipeline(&script->pipelines[i]);
    }
    free(script->pipelines);
    free(script);
}

// look at the next token without moving past it
static enum token_type peek(struct parser *parser)
{
    return parser->tokens[parser->position].type;
}

// move a word into the command so it only gets freed once
static struct word take_word(struct parser *parser)
{
    struct word word = parser->tokens[parser->position].word;
    // clear the old pointers because the command now owns this word
    memset(&parser->tokens[parser->position].word, 0, sizeof(word));
    parser->position++;
    return word;
}

static struct script *parse_sequence(struct parser *parser, int in_group);

// read one command or a group in brackets with its redirects
static int parse_command(struct parser *parser, struct command *command)
{
    int saw_item = 0;
    if (peek(parser) == TOK_OPEN)
    {
        parser->position++;
        command->group = parse_sequence(parser, 1);
        if (command->group == NULL)
        {
            return 0;
        }
        if (!command->group->count)
        {
            syntax_error(parser, "empty subshell");
            return 0;
        }
        if (peek(parser) != TOK_CLOSE)
        {
            syntax_error(parser, "unterminated subshell");
            return 0;
        }
        parser->position++;
        saw_item = 1;
    }
    while (!parser->failed)
    {
        enum token_type type = peek(parser);
        if (type == TOK_WORD)
        {
            if (command->group != NULL)
            {
                syntax_error(parser, "unexpected argument after subshell");
                return 0;
            }
            if (command->word_count >= MAX_ARGS - 1)
            {
                syntax_error(parser, "too many arguments");
                return 0;
            }
            struct word word = take_word(parser);
            if (!append_item((void **)&command->words, &command->word_count, sizeof(word), &word))
            {
                free_word(&word);
                parser->failed = 1;
                return 0;
            }
            saw_item = 1;
        }
        else if (type == TOK_IN || type == TOK_OUT || type == TOK_APPEND)
        {
            parser->position++;
            if (peek(parser) != TOK_WORD)
            {
                syntax_error(parser, "expected a filename after redirection");
                return 0;
            }
            struct redirection redirection = {0};
            if (type == TOK_IN)
            {
                redirection.type = REDIR_IN;
            }
            else if (type == TOK_OUT)
            {
                redirection.type = REDIR_OUT;
            }
            else
            {
                redirection.type = REDIR_APPEND;
            }
            redirection.filename = take_word(parser);
            if (!append_item((void **)&command->redirections, &command->redirection_count,
                             sizeof(redirection), &redirection))
            {
                free_word(&redirection.filename);
                parser->failed = 1;
                return 0;
            }
            saw_item = 1;
        }
        else
        {
            break;
        }
    }
    if (!saw_item || (!command->word_count && !command->group))
    {
        syntax_error(parser, "missing command");
        return 0;
    }
    return !parser->failed;
}

// read the commands joined by pipes
static int parse_pipeline(struct parser *parser, struct pipeline *pipeline)
{
    size_t start = parser->tokens[parser->position].start;
    while (!parser->failed)
    {
        struct command command = {0};
        if (!parse_command(parser, &command))
        {
            free_command(&command);
            return 0;
        }
        if (!append_item((void **)&pipeline->commands, &pipeline->command_count, sizeof(command),
                         &command))
        {
            free_command(&command);
            parser->failed = 1;
            return 0;
        }
        if (peek(parser) != TOK_PIPE)
        {
            break;
        }
        parser->position++;
    }
    size_t end = parser->tokens[parser->position].start;
    while (end > start && isspace((unsigned char)parser->line[end - 1]))
    {
        end--;
    }
    pipeline->text = strndup(parser->line + start, end - start);
    if (!pipeline->text)
    {
        perror("s3: allocation");
        parser->failed = 1;
        return 0;
    }
    return !parser->failed;
}

// read pipelines separated by a semicolon or background operator
static struct script *parse_sequence(struct parser *parser, int in_group)
{
    struct script *script = calloc(1, sizeof(*script));
    if (script == NULL)
    {
        perror("s3: allocation");
        parser->failed = 1;
        return NULL;
    }
    while (peek(parser) != TOK_END && !(in_group && peek(parser) == TOK_CLOSE))
    {
        struct pipeline pipeline = {0};
        if (!parse_pipeline(parser, &pipeline))
        {
            free_pipeline(&pipeline);
            free_script(script);
            return NULL;
        }
        enum token_type type = peek(parser);
        if (type == TOK_BACKGROUND)
        {
            pipeline.background = 1;
        }
        if (!append_item((void **)&script->pipelines, &script->count, sizeof(pipeline), &pipeline))
        {
            free_pipeline(&pipeline);
            parser->failed = 1;
            free_script(script);
            return NULL;
        }
        if (type == TOK_SEMI || type == TOK_BACKGROUND)
        {
            parser->position++;
        }
        else if (type == TOK_END || (in_group && type == TOK_CLOSE))
        {
            break;
        }
        else
        {
            syntax_error(parser, "unexpected operator");
            free_script(script);
            return NULL;
        }
    }
    return script;
}

// turn the text into commands and reject invalid syntax
struct script *parse_script(const char *line)
{
    struct parser parser = {.line = line};
    struct script *script = NULL;
    if (tokenize(&parser))
    {
        script = parse_sequence(&parser, 0);
        if (script && peek(&parser) != TOK_END)
        {
            syntax_error(&parser, "unexpected closing parenthesis");
            free_script(script);
            script = NULL;
        }
    }
    for (size_t i = 0; i < parser.count; i++)
    {
        free_word(&parser.tokens[i].word);
    }
    free(parser.tokens);
    return script;
}
