#pragma once

namespace Katabasis {

// Common constants
inline constexpr char MIME_TYPE_XFORM[] = "application/x-www-form-urlencoded";
inline constexpr char MIME_TYPE_JSON[] = "application/json";

// OAuth 2 Request Parameters
inline constexpr char OAUTH2_RESPONSE_TYPE[] = "response_type";
inline constexpr char OAUTH2_CLIENT_ID[] = "client_id";
inline constexpr char OAUTH2_CLIENT_SECRET[] = "client_secret";
inline constexpr char OAUTH2_USERNAME[] = "username";
inline constexpr char OAUTH2_PASSWORD[] = "password";
inline constexpr char OAUTH2_REDIRECT_URI[] = "redirect_uri";
inline constexpr char OAUTH2_SCOPE[] = "scope";
inline constexpr char OAUTH2_GRANT_TYPE_CODE[] = "code";
inline constexpr char OAUTH2_GRANT_TYPE_TOKEN[] = "token";
inline constexpr char OAUTH2_GRANT_TYPE_PASSWORD[] = "password";
inline constexpr char OAUTH2_GRANT_TYPE_DEVICE[] = "urn:ietf:params:oauth:grant-type:device_code";
inline constexpr char OAUTH2_GRANT_TYPE[] = "grant_type";
inline constexpr char OAUTH2_API_KEY[] = "api_key";
inline constexpr char OAUTH2_STATE[] = "state";
inline constexpr char OAUTH2_CODE[] = "code";

// OAuth 2 Response Parameters
inline constexpr char OAUTH2_ACCESS_TOKEN[] = "access_token";
inline constexpr char OAUTH2_REFRESH_TOKEN[] = "refresh_token";
inline constexpr char OAUTH2_EXPIRES_IN[] = "expires_in";
inline constexpr char OAUTH2_DEVICE_CODE[] = "device_code";
inline constexpr char OAUTH2_USER_CODE[] = "user_code";
inline constexpr char OAUTH2_VERIFICATION_URI[] = "verification_uri";
inline constexpr char OAUTH2_VERIFICATION_URL[] = "verification_url"; // Google sign-in
inline constexpr char OAUTH2_VERIFICATION_URI_COMPLETE[] = "verification_uri_complete";
inline constexpr char OAUTH2_INTERVAL[] = "interval";

// Parameter values
inline constexpr char AUTHORIZATION_CODE[] = "authorization_code";

// Standard HTTP headers
inline constexpr char HTTP_HTTP_HEADER[] = "HTTP";
inline constexpr char HTTP_AUTHORIZATION_HEADER[] = "Authorization";

}
