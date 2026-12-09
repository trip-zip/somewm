/*
 * pam_auth.c - PAM authentication for somewm lock screen
 *
 * Provides password verification via PAM (Pluggable Authentication Modules).
 * Uses the "login" PAM service by default.
 *
 * Security considerations:
 * - Password is cleared from memory after PAM call
 * - PAM conversation function only responds to password prompts
 * - Uses volatile pointer to prevent compiler from optimizing away the clear
 */

#include "pam_auth.h"

#ifdef TEST_PAM

#include <stdio.h>
#include <string.h>

int
pam_authenticate_user(const char *password, unsigned *delay_usec,
                      char msg[PAM_AUTH_MSG_LEN])
{
    *delay_usec = 0;
    msg[0] = '\0';
    if (password && strcmp(password, "testpass123") == 0)
        return 1;
    if (password && strcmp(password, "testdelay") == 0)
        *delay_usec = 1000000;
    else if (password && strcmp(password, "testlocked") == 0)
        snprintf(msg, PAM_AUTH_MSG_LEN, "%s", "Account locked (test) <5 min>");
    return 0;
}

#elif defined(HAVE_PAM)
#include <security/pam_appl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <pwd.h>

/* Thread-local storage for password during PAM conversation */
static __thread const char *pam_password = NULL;

/* What PAM told this attempt, reached through the conversation's appdata_ptr */
typedef struct {
    unsigned delay_usec;
    char *msg;
} pam_attempt_t;

#ifdef HAVE_PAM_FAIL_DELAY
/* Replaces PAM's own sleep on failure, which would block the main loop */
static void
pam_record_delay(int retval, unsigned usec_delay, void *appdata_ptr)
{
    pam_attempt_t *attempt = appdata_ptr;
    (void)retval;
    attempt->delay_usec = usec_delay;
}
#endif

/**
 * PAM conversation function - provides password when PAM asks for it.
 * Only responds to PAM_PROMPT_ECHO_OFF (password prompts).
 */
static int
pam_conversation(int num_msg, const struct pam_message **msg,
                 struct pam_response **resp, void *appdata_ptr)
{
    pam_attempt_t *attempt = appdata_ptr;
    int i;

    /* Allocate response array */
    *resp = calloc(num_msg, sizeof(struct pam_response));
    if (*resp == NULL)
        return PAM_BUF_ERR;

    for (i = 0; i < num_msg; i++) {
        switch (msg[i]->msg_style) {
        case PAM_PROMPT_ECHO_OFF:
            /* Password prompt - respond with the stored password */
            (*resp)[i].resp = strdup(pam_password ? pam_password : "");
            if (!(*resp)[i].resp)
                goto fail;
            (*resp)[i].resp_retcode = 0;
            break;

        case PAM_PROMPT_ECHO_ON:
            /* Username or other visible prompt - we don't handle these */
            (*resp)[i].resp = strdup("");
            if (!(*resp)[i].resp)
                goto fail;
            (*resp)[i].resp_retcode = 0;
            break;

        case PAM_ERROR_MSG:
        case PAM_TEXT_INFO:
            if (msg[i]->msg) {
                /* A module can send several lines, such as pam_faillock's
                 * lockout and its minutes left. Keep them all, in order. */
                size_t used = strlen(attempt->msg);
                snprintf(attempt->msg + used, PAM_AUTH_MSG_LEN - used, "%s%s",
                         used ? " " : "", msg[i]->msg);
            }
            (*resp)[i].resp = NULL;
            (*resp)[i].resp_retcode = 0;
            break;

        default:
            goto fail;
        }
    }

    return PAM_SUCCESS;

fail:
    for (int j = 0; j < i; j++)
        free((*resp)[j].resp);
    free(*resp);
    *resp = NULL;
    return PAM_BUF_ERR;
}

/**
 * Clear password from memory securely.
 * Uses volatile to prevent compiler from optimizing away the writes.
 */
static void
secure_clear(char *ptr, size_t len)
{
    volatile char *p = (volatile char *)ptr;
    while (len--)
        *p++ = 0;
}

/**
 * Authenticate user via PAM.
 *
 * @param password The password to verify
 * @return 1 if authentication successful, 0 if failed
 */
int
pam_authenticate_user(const char *password, unsigned *delay_usec,
                      char msg[PAM_AUTH_MSG_LEN])
{
    pam_handle_t *pamh = NULL;
    pam_attempt_t attempt = { 0, msg };
    struct pam_conv conv = { pam_conversation, &attempt };
    const char *username;
    struct passwd *pw;
    int ret;

    *delay_usec = 0;
    msg[0] = '\0';
    if (!password)
        return 0;

    /* Copy password to a local buffer so we can securely clear it.
     * The caller's pointer may reference Lua's interned string table,
     * which must not be written to. */
    size_t len = strlen(password);
    char *pw_copy = malloc(len + 1);
    if (!pw_copy)
        return 0;
    memcpy(pw_copy, password, len + 1);

    /* Get current username */
    pw = getpwuid(getuid());
    if (pw == NULL || pw->pw_name == NULL) {
        secure_clear(pw_copy, len);
        free(pw_copy);
        return 0;
    }
    username = pw->pw_name;

    /* Store password copy for conversation function */
    pam_password = pw_copy;

    /* Initialize PAM */
    ret = pam_start("login", username, &conv, &pamh);
    if (ret != PAM_SUCCESS) {
        pam_password = NULL;
        secure_clear(pw_copy, len);
        free(pw_copy);
        return 0;
    }

#ifdef HAVE_PAM_FAIL_DELAY
    {
        void (*delay_fn)(int, unsigned, void *) = pam_record_delay;
        const void *item;
        /* ISO C has no function-to-object pointer cast, so copy the bits */
        memcpy(&item, &delay_fn, sizeof(item));
        pam_set_item(pamh, PAM_FAIL_DELAY, item);
    }
#endif

    /* Authenticate */
    ret = pam_authenticate(pamh, 0);
    *delay_usec = attempt.delay_usec;

    /* Cleanup */
    pam_end(pamh, ret);
    pam_password = NULL;
    secure_clear(pw_copy, len);
    free(pw_copy);

    return ret == PAM_SUCCESS ? 1 : 0;
}

#else /* !HAVE_PAM */

/**
 * Fallback when PAM is not available - always fails.
 * This prevents unlock without proper authentication.
 */
int
pam_authenticate_user(const char *password, unsigned *delay_usec,
                      char msg[PAM_AUTH_MSG_LEN])
{
    (void)password;  /* unused */
    *delay_usec = 0;
    msg[0] = '\0';
    return 0;
}

#endif /* HAVE_PAM */
