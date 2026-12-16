/* The program version (generated at every build by src/app/version.cmake; docs/DIAGNOSTICS.md): shown in the window
 * title, the session log header and problem reports. */
#ifndef FZGX_APP_VERSION_H
#define FZGX_APP_VERSION_H

#ifdef __cplusplus
extern "C" {
#endif

/* "<project version> <commit>[-dirty.<diff hash>] <build date>", e.g. "0.1.9 35eec16 2026-11-02" */
extern const char fzgx_version[];
/* git's short hash of the commit built ("nogit" without git), with "-dirty.<diff hash>" for uncommitted changes */
extern const char fzgx_version_commit[];
/* the commit's date (YYYY-MM-DD, "" without git) and the build's date */
extern const char fzgx_version_commit_date[];
extern const char fzgx_version_build_date[];

/* Where the source code of this version is published (GNU General Public License, version 2), as the About page
 * shows it: the repository and the tag of this version. It names the version being released (a release candidate
 * names the version it becomes); the version commit of every new version changes the tag (docs/CODING.md). */
#define FZGX_SOURCE_LINK "https://github.com/FZGX-Project/Project-Zero (tag v1.0.0)"

#ifdef __cplusplus
}
#endif

#endif
