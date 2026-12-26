#ifndef SOMEWM_CLIENT_COMMANDS_H
#define SOMEWM_CLIENT_COMMANDS_H

#include <stdio.h>

struct client_group_info {
	const char *name;
	const char *summary;
	const char *description;
	const char *footer;
};

struct client_cmd_info {
	const char *group;
	const char *name;
	const char *section;
	const char *args;
	const char *summary;
	const char *details;
	const char *arg_completions;
	int payload_after_first;
};

const struct client_group_info *client_find_group(const char *name);
const struct client_cmd_info *client_find_standalone(const char *name);
const struct client_cmd_info *client_find_subcommand(const char *group,
                                                     const char *name);

void client_print_top_help(FILE *out, const char *progname);
void client_print_all_help(FILE *out, const char *progname);
void client_print_group_help(FILE *out, const char *progname,
                             const struct client_group_info *group);
void client_print_cmd_help(FILE *out, const char *progname,
                           const struct client_cmd_info *cmd);
int client_print_completions(const char *shell);

#endif
