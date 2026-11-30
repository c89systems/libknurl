#define _POSIX_C_SOURCE 200809L
#include "auth.h"
#include <knurl/auth.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

enum auth_operation {
    AUTH_INIT,
    AUTH_PRUNE,
    AUTH_PASSWORD,
    AUTH_EMAIL,
    AUTH_TOTP,
    AUTH_ENABLE,
    AUTH_DISABLE,
    AUTH_CLIENT_ISSUE,
    AUTH_CLIENT_REVOKE,
    AUTH_KEY_ISSUE,
    AUTH_KEY_REVOKE,
    AUTH_NO_OPERATION
};

enum auth_input {
    AUTH_STORE,
    AUTH_USER,
    AUTH_ADDRESS,
    AUTH_USERS_ID,
    AUTH_POLICY,
    AUTH_CLIENT,
    AUTH_KEY_ID,
    AUTH_ROTATE,
    AUTH_INPUT_COUNT
};

#define INPUT(name) (1U << AUTH_##name)
#define DEFAULT_STORE "./auth-state"

struct auth_flag {
    const char *long_name;
    const char *short_name;
};

static const struct auth_flag input_flags[AUTH_INPUT_COUNT] = {
    {"--store", "-s"},    {"--user", "-u"},   {"--email", "-e"},
    {"--users-id", NULL}, {"--policy", "-p"}, {"--client", "-c"},
    {"--key-id", "-k"},   {"--rotate", "-r"}};

static const struct {
    struct auth_flag flag;
    unsigned int required;
    unsigned int optional;
} operations[AUTH_NO_OPERATION] = {
    {{"--init", "-i"}, 0, 0},
    {{"--prune", NULL}, 0, 0},
    {{"--user-password", "-P"}, INPUT(USER), 0},
    {{"--user-email", NULL}, INPUT(USER) | INPUT(ADDRESS), 0},
    {{"--user-totp", "-t"}, INPUT(USER), INPUT(ROTATE) | INPUT(USERS_ID)},
    {{"--user-enable", NULL}, INPUT(USER), INPUT(USERS_ID)},
    {{"--user-disable", NULL}, INPUT(USER), INPUT(USERS_ID)},
    {{"--client-issue", NULL}, INPUT(POLICY) | INPUT(CLIENT), 0},
    {{"--client-revoke", NULL}, INPUT(POLICY) | INPUT(CLIENT), 0},
    {{"--key-issue", "-I"}, INPUT(POLICY) | INPUT(KEY_ID), 0},
    {{"--key-revoke", "-R"}, INPUT(POLICY) | INPUT(KEY_ID), 0}};

struct auth_options {
    enum auth_operation operation;
    const char *values[AUTH_INPUT_COUNT];
    unsigned int provided;
};

static int usage(void)
{
    fputs(
        "Usage: knurl -a auth [OPTION]...\n"
        "Manage a private authentication store.\n\n"
        "Operations:\n"
        "  -i, --init             Create the private store and its key.\n"
        "      --prune            Remove expired or invalidated state.\n"
        "  -P, --user-password    Set a password from stdin. Requires --user.\n"
        "      --user-email       Set the login address.\n"
        "                         Requires --user and --email.\n",
        stdout);
    fputs(
        "  -t, --user-totp        Print a TOTP enrollment URI. Requires "
        "--user.\n"
        "                         Accepts --rotate and --users-id.\n"
        "      --user-enable      Enable an account. Requires --user.\n"
        "      --user-disable     Disable an account and revoke its sessions\n"
        "                         and credentials. Requires --user.\n"
        "                         Enable and disable also accept --users-id.\n",
        stdout);
    fputs("      --client-issue     Issue or rotate a Basic secret and print "
          "it once.\n"
          "      --client-revoke    Revoke a Basic credential.\n"
          "                         Both require --policy and --client.\n"
          "  -I, --key-issue        Issue or rotate a Bearer key and print it "
          "once.\n"
          "  -R, --key-revoke       Revoke a Bearer key.\n"
          "                         Both require --policy and --key-id.\n\n",
          stdout);
    fputs(
        "Options:\n"
        "  -s, --store=DIRECTORY  Private state directory, such as /srv/auth.\n"
        "                         Defaults to " DEFAULT_STORE
        " in the working directory.\n"
        "  -u, --user=USER        Account name, such as alice. For "
        "--users-id,\n"
        "                         use the canonical name from that backend.\n"
        "  -e, --email=ADDRESS    Address for login codes, such as "
        "alice@example.com.\n"
        "  -r, --rotate           Replace an existing TOTP seed.\n",
        stdout);
    fputs("      --users-id=ID      Match users_id on an external C user "
          "backend,\n"
          "                         such as staff-ldap. Defaults to native "
          "accounts.\n"
          "  -p, --policy=NAME      Match the name in knurl.auth{name = 'api'} "
          "or\n"
          "                         knurl_auth_config.name. You choose the "
          "name.\n"
          "  -c, --client=ID        Client identifier used as the Basic "
          "username.\n"
          "  -k, --key-id=ID        Your label for a Bearer key, such as "
          "deployment.\n"
          "  -h, --help             Display this help and exit.\n",
          stdout);
    fputs(
        "\nPolicy and backend names use 1 to 128 ASCII letters, digits, dots,\n"
        "underscores, or hyphens. Names are case-sensitive. User, client, and\n"
        "key identifiers also allow @ and +. To rotate or revoke a "
        "credential,\n"
        "reuse its policy name and client or key identifier.\n"
        "\nSelect at most one operation. --store alone implies --init.\n"
        "--email implies --user-email and --rotate implies --user-totp.\n",
        stdout);
    fputs(
        "\nExamples:\n"
        "  knurl -a auth --init\n"
        "  knurl -a auth -P -u alice\n"
        "  knurl -a auth -u alice -e alice@example.com\n"
        "  knurl -a auth --client-issue --policy=service --client=pipeline\n"
        "  knurl -a auth --key-issue --policy=api --key-id=deployment\n"
        "\nIn Lua, set method = 'machine' on the Basic policy and\n"
        "method = 'bearer' on the Bearer policy. Use the same name and store\n"
        "in Lua and here. See knurl -a docs for complete examples.\n",
        stdout);
    return 0;
}

static int option_error(const char *option, const char *message)
{
    fprintf(stderr, "knurl auth: %s%s%s\n", option != NULL ? option : "",
            option != NULL ? " " : "", message);
    return 2;
}

static int flag_matches(const struct auth_flag *flag, const char *argument,
                        size_t length)
{
    return (strlen(flag->long_name) == length &&
            strncmp(argument, flag->long_name, length) == 0) ||
           (flag->short_name != NULL && length == 2 &&
            strncmp(argument, flag->short_name, length) == 0);
}

static int parse_options(int argc, char **argv, struct auth_options *options)
{
    size_t j;
    int i;
    unsigned int required, allowed;
    memset(options, 0, sizeof(*options));
    options->operation = AUTH_NO_OPERATION;
    options->values[AUTH_STORE] = DEFAULT_STORE;
    for (i = 0; i < argc; ++i) {
        const char *argument = argv[i], *value = strchr(argument, '=');
        size_t length =
            value != NULL ? (size_t)(value - argument) : strlen(argument);
        for (j = 0; j < AUTH_NO_OPERATION; ++j)
            if (value == NULL &&
                flag_matches(&operations[j].flag, argument, length))
                break;
        if (j < AUTH_NO_OPERATION) {
            if (options->operation != AUTH_NO_OPERATION)
                return option_error(NULL, "select exactly one operation");
            options->operation = (enum auth_operation)j;
            continue;
        }
        for (j = 0; j < AUTH_INPUT_COUNT; ++j)
            if (flag_matches(&input_flags[j], argument, length))
                break;
        if (j == AUTH_INPUT_COUNT)
            return option_error(NULL,
                                "unexpected argument. See -a auth --help");
        if (options->provided & (1U << j))
            return option_error(input_flags[j].long_name,
                                "was supplied more than once");
        options->provided |= 1U << j;
        if (j == AUTH_ROTATE) {
            if (value != NULL)
                return option_error(input_flags[j].long_name, "takes no value");
        } else {
            if (value != NULL)
                ++value;
            else if (i + 1 < argc && argv[i + 1][0] != '-')
                value = argv[++i];
            if (value == NULL || *value == 0)
                return option_error(input_flags[j].long_name,
                                    "requires a value");
            options->values[j] = value;
        }
    }
    if (options->operation == AUTH_NO_OPERATION) {
        if (options->provided & INPUT(ADDRESS))
            options->operation = AUTH_EMAIL;
        else if (options->provided & INPUT(ROTATE))
            options->operation = AUTH_TOTP;
        else if (options->provided == INPUT(STORE))
            options->operation = AUTH_INIT;
        else
            return option_error(NULL,
                                "select one operation. See -a auth --help");
    }
    required = operations[options->operation].required;
    allowed = required | operations[options->operation].optional | INPUT(STORE);
    for (j = 0; j < AUTH_INPUT_COUNT; ++j) {
        unsigned int bit = 1U << j;
        if ((required & bit) && !(options->provided & bit))
            return option_error(input_flags[j].long_name,
                                "is required for this operation");
        if ((options->provided & bit) && !(allowed & bit))
            return option_error(input_flags[j].long_name,
                                "does not apply to this operation");
    }
    return 0;
}

static void clear(char *text, size_t length)
{
    volatile char *p = text;
    while (length-- != 0)
        *p++ = 0;
}

static volatile sig_atomic_t interrupted;

static void interrupt(int signal_number) { interrupted = signal_number; }

static int read_secret(char *out, size_t capacity, const char *label)
{
    static const int signals[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGTSTP};
    struct sigaction handler, previous[sizeof(signals) / sizeof(signals[0])];
    struct termios saved, quiet;
    int ch = 0, tty = isatty(STDIN_FILENO);
    int changed = 0, ok = 1;
    size_t length = 0, count = 0;
    if (tty) {
        if (tcgetattr(STDIN_FILENO, &saved) != 0)
            return 0;
        memset(&handler, 0, sizeof(handler));
        sigemptyset(&handler.sa_mask);
        handler.sa_handler = interrupt;
        for (count = 0; count < sizeof(signals) / sizeof(signals[0]); ++count)
            if (sigaction(signals[count], &handler, &previous[count]) != 0)
                break;
        quiet = saved;
        quiet.c_lflag &= (tcflag_t)~ECHO;
        if (count == sizeof(signals) / sizeof(signals[0]) &&
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet) == 0) {
            changed = 1;
            fprintf(stderr, "%s: ", label);
            fflush(stderr);
        } else {
            ok = 0;
        }
    }
    while (ok && interrupted == 0 && length + 1 < capacity &&
           (ch = fgetc(stdin)) != EOF && ch != '\n' && ch != 0)
        out[length++] = (char)ch;
    if (changed) {
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved) != 0)
            ok = 0;
        fputc('\n', stderr);
    }
    while (count != 0) {
        --count;
        (void)sigaction(signals[count], &previous[count], NULL);
    }
    if (interrupted != 0) {
        (void)raise((int)interrupted);
        ok = 0;
    }
    out[length] = 0;
    return ok && length != 0 && (ch == '\n' || (ch == EOF && !ferror(stdin)));
}

int knurl_auth_cli(int argc, char **argv)
{
    struct auth_options options;
    knurl_auth_json *json = NULL;
    knurl_error error;
    knurl_status status;
    const char *store, *user, *users_id, *policy, *print_error = NULL;
    char secret[1026];
    int result;
    if (argc == 0 || (argc == 1 && (strcmp(argv[0], "-h") == 0 ||
                                    strcmp(argv[0], "--help") == 0)))
        return usage();
    result = parse_options(argc, argv, &options);
    if (result != 0)
        return result;
    store = options.values[AUTH_STORE];
    if (options.operation == AUTH_INIT) {
        status = knurl_auth_json_init(store, &error);
        goto done;
    }
    status = knurl_auth_json_open(store, &json, &error);
    if (status != KNURL_OK)
        goto done;

    user = options.values[AUTH_USER];
    users_id = options.values[AUTH_USERS_ID];
    policy = options.values[AUTH_POLICY];
    switch (options.operation) {
    case AUTH_PRUNE:
        status = json->prune(json, &error);
        break;
    case AUTH_PASSWORD:
        if (!read_secret(secret, sizeof(secret), "Password")) {
            clear(secret, sizeof(secret));
            knurl_auth_json_close(json);
            return option_error(NULL, "enter a single password on stdin");
        }
        status = json->admin(json, KNURL_AUTH_USER_PASSWORD, NULL, user, secret,
                             &error);
        break;
    case AUTH_EMAIL:
        status = json->admin(json, KNURL_AUTH_USER_EMAIL, NULL, user,
                             options.values[AUTH_ADDRESS], &error);
        break;
    case AUTH_TOTP:
        status = json->enroll_totp(json, users_id, user,
                                   (options.provided & INPUT(ROTATE)) != 0,
                                   secret, &error);
        print_error = "enrollment was stored but could not be printed. "
                      "Run with --rotate";
        break;
    case AUTH_ENABLE:
    case AUTH_DISABLE:
        status = json->admin(json,
                             options.operation == AUTH_ENABLE
                                 ? KNURL_AUTH_USER_ENABLE
                                 : KNURL_AUTH_USER_DISABLE,
                             users_id, user, NULL, &error);
        break;
    case AUTH_CLIENT_ISSUE:
        status = json->issue(json, policy, options.values[AUTH_CLIENT], secret,
                             &error);
        print_error = "credential was issued but could not be printed. "
                      "Issue it again";
        break;
    case AUTH_CLIENT_REVOKE:
        status =
            json->revoke(json, policy, options.values[AUTH_CLIENT], &error);
        break;
    case AUTH_KEY_ISSUE:
        status = json->issue_bearer(json, policy, options.values[AUTH_KEY_ID],
                                    secret, &error);
        print_error = "credential was issued but could not be printed. "
                      "Issue it again";
        break;
    case AUTH_KEY_REVOKE:
        status = json->revoke_bearer(json, policy, options.values[AUTH_KEY_ID],
                                     &error);
        break;
    case AUTH_INIT:
    case AUTH_NO_OPERATION:
        break;
    }
done:
    if (status == KNURL_OK && print_error != NULL &&
        (puts(secret) == EOF || fflush(stdout) != 0)) {
        fprintf(stderr, "knurl auth: %s\n", print_error);
        result = 1;
    }
    clear(secret, sizeof(secret));
    knurl_auth_json_close(json);
    if (status == KNURL_OK)
        return result;
    fprintf(stderr, "knurl auth: %s\n", error.message);
    return 1;
}
