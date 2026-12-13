/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Hypnotize
 */

#ifndef GOG_CLOUD_SAVES_H
#define GOG_CLOUD_SAVES_H

#include <gio/gio.h>

G_BEGIN_DECLS

/* GOG Galaxy's cloud saves for a game installed in a Wine or Proton prefix,
 * or natively for Linux, the way GOG Galaxy itself does them:
 *   1. the game's newest Galaxy (generation 2) build on content-system.gog.com
 *      and its manifest give the game's client id and secret;
 *   2. lgogdownloader's GOG Galaxy login (its galaxy_tokens.json, only read)
 *      is exchanged at auth.gog.com for a login of the game's client,
 *      without a new session, as Galaxy does;
 *   3. remote-config.gog.com says where the game keeps its saves
 *      ("<?APPLICATION_DATA_ROAMING?>\\StardewValley"), found here in the
 *      prefix, or for a native Linux install in the folder the player chose
 *      for it or a known rule's (see gog_cloud_linux_rule());
 *   4. cloudstorage.gog.com/v1/<user>/<client> lists, sends and fetches them.
 * Blocking: call these from a worker thread. */

#define GOG_CLOUD_ERROR (gog_cloud_error_quark ())
GQuark gog_cloud_error_quark (void);

typedef enum
{
  GOG_CLOUD_ERROR_NEEDS_LOGIN,   /* no usable GOG Galaxy login: log in again */
  GOG_CLOUD_ERROR_NOT_SUPPORTED, /* GOG keeps no cloud saves for this game */
  GOG_CLOUD_ERROR_FAILED,        /* network, server or file trouble */
} GogCloudError;

typedef enum
{
  GOG_CLOUD_IN_SYNC,      /* the same here and on GOG */
  GOG_CLOUD_ONLY_ON_GOG,
  GOG_CLOUD_ONLY_HERE,
  GOG_CLOUD_NEWER_ON_GOG,
  GOG_CLOUD_NEWER_HERE,
  GOG_CLOUD_NO_FOLDER,    /* on GOG, under a location with no folder here */
} GogCloudState;

typedef struct
{
  gchar *name;        /* GOG's name for it: "<location>/<path under it>" */
  GogCloudState state;
  gchar *local_path;  /* where it is or goes here; NULL when GOG has it under a
                       * location the game no longer has */
  guint64 local_size;
  gint64 local_mtime; /* unix time; 0 when not here */
  guint64 cloud_size;
  gint64 cloud_mtime; /* 0 when not on GOG, or GOG gave no time */
  gboolean on_cloud;  /* GOG has it */
  gchar *cloud_hash;  /* MD5, hex; may be NULL */
} GogCloudFile;

void gog_cloud_file_free (GogCloudFile *file);

/* The installed game. */
typedef struct
{
  gint64 product_id;
  const char *install_dir;
  const char *wine_root; /* the prefix's root, which has drive_c; NULL for a
                          * native Linux install */
  const char *wine_user; /* the user folder under drive_c/users, e.g. "steamuser";
                          * another one found there is used when it is missing */
  GHashTable *chosen;    /* native: location name -> the folder the player chose
                          * for it (gog_cloud_load_folders()); may be NULL */
} GogCloudGame;

/* Where a save location's folder here came from. */
typedef enum
{
  GOG_CLOUD_FOLDER_NONE,   /* none yet: the player has to choose one */
  GOG_CLOUD_FOLDER_PREFIX, /* in the Wine or Proton prefix */
  GOG_CLOUD_FOLDER_RULE,   /* a known rule's folder, which the game has made */
  GOG_CLOUD_FOLDER_CHOSEN, /* the one the player chose */
} GogCloudFolderSource;

typedef struct
{
  gchar *name;       /* GOG's name for it, the cloud side */
  gchar *location;   /* GOG's Windows template */
  gchar *folder;     /* the folder here; NULL with GOG_CLOUD_FOLDER_NONE */
  gchar *suggestion; /* with GOG_CLOUD_FOLDER_NONE: a known rule's folder,
                      * which the game hasn't made yet; else NULL */
  GogCloudFolderSource source;
} GogCloudLocation;

void gog_cloud_location_free (GogCloudLocation *location);

typedef struct _GogCloudSession GogCloudSession;

/* Steps 1 to 3. NULL with error set when it can't be done. */
GogCloudSession *gog_cloud_connect (const GogCloudGame *game, GCancellable *cancellable,
                                    GError **error);
void             gog_cloud_session_free (GogCloudSession *session);

/* The game's save locations and their folders here. Element type:
 * GogCloudLocation*. Transfer none: ref it to keep it. */
GPtrArray *gog_cloud_session_get_locations (GogCloudSession *session);

/* Every save, on GOG or here, sorted by name. Element type: GogCloudFile*. */
GPtrArray *gog_cloud_list (GogCloudSession *session, GCancellable *cancellable, GError **error);

/* Called before each file, from the calling thread. */
typedef void (*GogCloudProgress) (guint done, guint total, const char *name, gpointer user_data);

/* Fetches files (GogCloudFile*, from gog_cloud_list()) from GOG. A file
 * here that is replaced is copied to backup_dir first (under its name),
 * and a fetched file gets GOG's time. Stops at the first failure. */
gboolean gog_cloud_download (GogCloudSession *session, GPtrArray *files, const char *backup_dir,
                             GogCloudProgress progress, gpointer user_data,
                             GCancellable *cancellable, GError **error);

/* Sends files to GOG, gzipped like GOG Galaxy's. Afterwards each sent file here gets the time GOG gave
 * it, so that the two compare as the same. */
gboolean gog_cloud_upload (GogCloudSession *session, GPtrArray *files, GogCloudProgress progress,
                           gpointer user_data, GCancellable *cancellable, GError **error);

/* Where replaced saves of product_id are kept, a new folder per download
 * (the newest ten are kept). Transfer full. */
gchar *gog_cloud_backup_dir (gint64 product_id);

/* The folders the player chose for a native install's save locations:
 * location name -> folder. Never NULL. Transfer full. */
GHashTable *gog_cloud_load_folders (gint64 product_id);

/* Keeps folder as the one for location name of product_id; NULL forgets
 * it, so the known rule, if any, is used again. */
gboolean gog_cloud_save_folder (gint64 product_id, const char *name, const char *folder,
                                GError **error);

/* FALSE for a folder that must not be a save folder: not absolute, the
 * root, the home folder or one above it, or the home folder's
 * .local/share, .config and the like, whose whole contents would be sent. */
gboolean gog_cloud_folder_is_usable (const char *folder);

/* ---- the parts, exposed for tests ---- */

/* The manifest address of the newest generation 2 build in a builds
 * listing, the default branch's before others. NULL if there is none.
 * Transfer full. */
gchar *gog_cloud_parse_builds (const char *json);

/* A build manifest (zlib-compressed JSON, or plain): the game's client id
 * and secret. FALSE when they aren't there. */
gboolean gog_cloud_parse_manifest (const guint8 *data, gsize len, gchar **client_id,
                                   gchar **client_secret);

/* remote-config's answer: the Windows save locations as name, template,
 * name, template... (GOG's default one when it gives none). NULL when cloud
 * saves are off for the game. Transfer full. */
GStrv gog_cloud_parse_locations (const char *json, const char *client_id);

/* A location template as a folder in the game's prefix: "<?VAR?>" replaced,
 * backslashes made slashes, and each folder that exists in another case
 * found as it is. NULL for a variable it doesn't know. Transfer full. */
gchar *gog_cloud_resolve_location (const char *location, const GogCloudGame *game);

/* A location template as a folder for the native Linux build, by the rules
 * game engines follow on both systems; NULL where there is none:
 *   <?APPLICATION_DATA_ROAMING?>/org/game: SDL's pref path, $XDG_DATA_HOME/org/game;
 *   <?APPLICATION_DATA_LOCAL_LOW?>/company/product: Unity's persistent data
 *     path, $XDG_CONFIG_HOME/unity3d/company/product;
 *   <?INSTALL?>/x: under the install folder, or its game folder (GOG's
 *     Linux installers put the game there) when only that has it.
 * At least one folder below the variable, and no "." or "..". Folders that
 * exist in another case are found as they are. Whether it exists is the
 * caller's to check. Transfer full. */
gchar *gog_cloud_linux_rule (const char *location, const GogCloudGame *game);

/* The chosen folders of file path (the format gog_cloud_load_folders()
 * reads) for product_id, and keeping one there. */
GHashTable *gog_cloud_read_folders (const char *path, gint64 product_id);
gboolean    gog_cloud_write_folder (const char *path, gint64 product_id, const char *name,
                                    const char *folder, GError **error);

/* The save locations of a game from GOG's templates (name, template...):
 * placed in the prefix, or for a native install in the chosen folder, else
 * the known rule's when it exists, else none. Transfer full. */
GPtrArray *gog_cloud_place_locations (GStrv templates, const GogCloudGame *game);

/* A cloud listing (gog_cloud_parse_listing()) with the save files in the
 * locations' folders added, each with its state. Takes listing. */
GPtrArray *gog_cloud_merge_local (GPtrArray *listing, GPtrArray *locations);

/* cloudstorage's listing as GogCloudFile*s with only the cloud fields set,
 * leaving out names that could reach outside a save folder. */
GPtrArray *gog_cloud_parse_listing (const char *json);

/* TRUE for a name that stays inside its location: no empty, "." or ".."
 * parts, not absolute. */
gboolean gog_cloud_name_is_safe (const char *name);

/* The state of a save known on both sides: the same when the checksums
 * match (a file sent unpacked), else by time. local_md5 may be NULL. */
GogCloudState gog_cloud_compare (gint64 local_mtime, guint64 local_size, const char *local_md5,
                                 gint64 cloud_mtime, guint64 cloud_size, const char *cloud_hash);

G_END_DECLS

#endif
