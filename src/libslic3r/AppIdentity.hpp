#ifndef slic3r_AppIdentity_hpp_
#define slic3r_AppIdentity_hpp_

// How this application presents itself to other systems: web services, web pages, the desktop and other programs.
//
// This is on purpose not the same as:
// - SLIC3R_APP_NAME and SLIC3R_APP_KEY, which are written in 3MF files, G-code and the name of the settings file, and have to
//   stay as they are to exchange files with Bambu Studio.
// - SLIC3R_VERSION, the version of Bambu Studio that this application is based on. File formats, printer profiles and the
//   binary interface of the networking plugin depend on it, so it is only used to choose compatible files.

#define MOSU_APP_NETWORK_NAME "MosuStudioAI"
#define MOSU_APP_ID           "com.mosustudio.ai"
#define MOSU_APP_VERSION      "0.1.0"
// The same version in the four fields of two digits that X-BBL-Client-Version uses
#define MOSU_APP_VERSION_FULL "00.01.00.00"
#define MOSU_APP_USER_AGENT   MOSU_APP_NETWORK_NAME "/" MOSU_APP_VERSION

// Whether this application may start prints on printers of Bambu Lab itself. Bambu Lab has not given permission for that, so
// the sliced plate is opened in Bambu Studio instead. With permission, set this to true: the own print window and its options
// in the menu of the print button come back, and become the default again.
constexpr bool MOSU_DIRECT_PRINT = false;

#endif
