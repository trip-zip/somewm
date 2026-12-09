/*
 * pam_auth.h - PAM authentication for somewm lock screen
 */

#ifndef PAM_AUTH_H
#define PAM_AUTH_H

#define PAM_AUTH_MSG_LEN 256

/**
 * Authenticate user via PAM.
 *
 * Uses the "login" PAM service to verify the password against
 * the current user's credentials.
 *
 * Security notes:
 * - Password is cleared from memory after verification
 * - Returns 0 (failure) if PAM is not available at compile time
 *
 * @param password The password to verify (will be cleared after use)
 * @param delay_usec Receives the failure delay PAM requested for this
 *        attempt in microseconds, 0 when none. PAM does not sleep.
 * @param msg Receives every PAM_ERROR_MSG and PAM_TEXT_INFO text of this
 *        attempt in arrival order, joined by one space and truncated to
 *        PAM_AUTH_MSG_LEN, empty when none. Emptied before PAM is called.
 * @return 1 if authentication successful, 0 if failed
 */
int pam_authenticate_user(const char *password, unsigned *delay_usec,
                          char msg[PAM_AUTH_MSG_LEN]);

#endif /* PAM_AUTH_H */
