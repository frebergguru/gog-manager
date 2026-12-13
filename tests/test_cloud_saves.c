/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Hypnotize
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include "../src/cloud_saves.h"

static void
test_builds (void)
{
  /* The default branch's newest Gen 2 build, before a beta's. */
  gchar *link = gog_cloud_parse_builds (
      "{\"items\": ["
      " {\"generation\": 1, \"branch\": null, \"link\": \"https://x/gen1\"},"
      " {\"generation\": 2, \"branch\": \"compatibility\", \"link\": \"https://x/compat\"},"
      " {\"generation\": 2, \"branch\": null, \"link\": \"https://x/main\"}]}");
  g_assert_cmpstr (link, ==, "https://x/main");
  g_free (link);
  link = gog_cloud_parse_builds ("{\"items\": [{\"generation\": 2, \"branch\": \"beta\", \"link\": \"https://x/b\"}]}");
  g_assert_cmpstr (link, ==, "https://x/b");
  g_free (link);
  g_assert_null (gog_cloud_parse_builds ("{\"items\": []}"));
  g_assert_null (gog_cloud_parse_builds ("not json"));
}

static void
test_manifest (void)
{
  const char *json = "{\"clientId\": \"123\", \"clientSecret\": \"abc\", \"installDirectory\": \"G\"}";
  gchar *id = NULL, *secret = NULL;
  g_assert_true (gog_cloud_parse_manifest ((const guint8 *) json, strlen (json), &id, &secret));
  g_assert_cmpstr (id, ==, "123");
  g_assert_cmpstr (secret, ==, "abc");
  g_free (id);
  g_free (secret);

  /* As GOG's CDN gives it: zlib-compressed. */
  GZlibCompressor *z = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, -1);
  guint8 packed[512];
  gsize read = 0, written = 0;
  g_assert_cmpint (g_converter_convert (G_CONVERTER (z), json, strlen (json), packed, sizeof packed,
                                        G_CONVERTER_INPUT_AT_END, &read, &written, NULL),
                   ==, G_CONVERTER_FINISHED);
  g_object_unref (z);
  g_assert_true (gog_cloud_parse_manifest (packed, written, &id, &secret));
  g_assert_cmpstr (id, ==, "123");
  g_free (id);
  g_free (secret);

  g_assert_false (gog_cloud_parse_manifest ((const guint8 *) "{}", 2, &id, &secret));
  g_assert_null (id);
}

static void
test_locations (void)
{
  GStrv l = gog_cloud_parse_locations (
      "{\"content\": {\"MacOS\": {\"cloudStorage\": {\"enabled\": true}},"
      " \"Windows\": {\"cloudStorage\": {\"enabled\": true, \"locations\": ["
      "  {\"name\": \"saves\", \"location\": \"<?APPLICATION_DATA_ROAMING?>\\\\\\\\StardewValley\"},"
      "  {\"name\": \"../evil\", \"location\": \"<?INSTALL?>\"}]}}}}",
      "42");
  g_assert_cmpuint (g_strv_length (l), ==, 2);
  g_assert_cmpstr (l[0], ==, "saves");
  g_assert_cmpstr (l[1], ==, "<?APPLICATION_DATA_ROAMING?>\\\\StardewValley");
  g_strfreev (l);

  /* On, but no places named: Galaxy's own. */
  l = gog_cloud_parse_locations ("{\"content\": {\"Windows\": {\"cloudStorage\": {\"enabled\": true, \"locations\": []}}}}", "42");
  g_assert_cmpstr (l[0], ==, "__default");
  g_assert_cmpstr (l[1], ==, "<?APPLICATION_DATA_LOCAL?>/GOG.com/Galaxy/Applications/42/Storage");
  g_strfreev (l);

  g_assert_null (gog_cloud_parse_locations ("{\"content\": {\"Windows\": {\"cloudStorage\": {\"enabled\": false}}}}", "42"));
  g_assert_null (gog_cloud_parse_locations ("{\"content\": {}}", "42"));
}

static void
test_resolve (void)
{
  gchar *root = g_dir_make_tmp ("gog-cloud-XXXXXX", NULL);
  gchar *pfx = g_build_filename (root, "pfx", NULL);
  /* Wine named the user folder after another login, and the game wrote
   * "MyGame" where GOG says "mygame". */
  gchar *roaming = g_build_filename (pfx, "drive_c", "users", "someone", "AppData", "Roaming",
                                     "MyGame", NULL);
  g_assert_cmpint (g_mkdir_with_parents (roaming, 0755), ==, 0);
  GogCloudGame game = { 1, "/games/g", pfx, "steamuser", NULL };

  gchar *path = gog_cloud_resolve_location ("<?APPLICATION_DATA_ROAMING?>\\\\mygame\\saves", &game);
  gchar *want = g_build_filename (roaming, "saves", NULL);
  g_assert_cmpstr (path, ==, want);
  g_free (want);
  g_free (path);

  path = gog_cloud_resolve_location ("<?INSTALL?>/Saves", &game);
  g_assert_cmpstr (path, ==, "/games/g/Saves");
  g_free (path);

  path = gog_cloud_resolve_location ("<?SAVED_GAMES?>/G", &game);
  want = g_build_filename (pfx, "drive_c", "users", "someone", "Saved Games", "G", NULL);
  g_assert_cmpstr (path, ==, want);
  g_free (want);
  g_free (path);

  path = gog_cloud_resolve_location ("C:\\ProgramData\\G", &game);
  want = g_build_filename (pfx, "drive_c", "ProgramData", "G", NULL);
  g_assert_cmpstr (path, ==, want);
  g_free (want);
  g_free (path);

  g_assert_null (gog_cloud_resolve_location ("<?HOME?>/.config/G", &game));
  g_assert_null (gog_cloud_resolve_location ("D:\\G", &game));

  gchar *argv[] = { (gchar *) "rm", (gchar *) "-rf", root, NULL };
  g_spawn_sync (NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL);
  g_free (roaming);
  g_free (pfx);
  g_free (root);
}

static void
test_listing (void)
{
  GPtrArray *files = gog_cloud_parse_listing (
      "[{\"name\": \"saves/b.sav\", \"bytes\": 10, \"hash\": \"ABCDEF\","
      "  \"last_modified\": \"2026-10-01T12:00:00+00:00\"},"
      " {\"name\": \"saves/a.sav\", \"bytes\": 5, \"last_modified\": \"2026-10-01T12:00:00\"},"
      " {\"name\": \"saves/../../etc/x\", \"bytes\": 1},"
      " {\"name\": \"/abs\", \"bytes\": 1},"
      " {\"name\": \"nofolder\", \"bytes\": 1}]");
  g_assert_cmpuint (files->len, ==, 2);
  GogCloudFile *a = g_ptr_array_index (files, 0);
  GogCloudFile *b = g_ptr_array_index (files, 1);
  g_assert_cmpstr (a->name, ==, "saves/a.sav");
  g_assert_cmpint (a->cloud_mtime, ==, 1790856000);
  g_assert_null (a->cloud_hash);
  g_assert_cmpstr (b->cloud_hash, ==, "abcdef");
  g_assert_cmpuint (b->cloud_size, ==, 10);
  g_assert_cmpint (b->state, ==, GOG_CLOUD_ONLY_ON_GOG);
  g_ptr_array_unref (files);

  g_assert_true (gog_cloud_name_is_safe ("saves/slot 1/data.bin"));
  g_assert_false (gog_cloud_name_is_safe ("saves//x"));
  g_assert_false (gog_cloud_name_is_safe ("saves/./x"));
  g_assert_false (gog_cloud_name_is_safe ("saves\\x"));
  g_assert_false (gog_cloud_name_is_safe (""));
}

static void
test_compare (void)
{
  /* The same content is the same, whatever the times. */
  g_assert_cmpint (gog_cloud_compare (100, 5, "aa", 5000, 5, "AA"), ==, GOG_CLOUD_IN_SYNC);
  g_assert_cmpint (gog_cloud_compare (5000, 5, "aa", 100, 5, "bb"), ==, GOG_CLOUD_NEWER_HERE);
  g_assert_cmpint (gog_cloud_compare (100, 5, "aa", 5000, 5, "bb"), ==, GOG_CLOUD_NEWER_ON_GOG);
  /* GOG's time, given to a file fetched or sent: the same, within a
   * second or two. */
  g_assert_cmpint (gog_cloud_compare (1001, 5, NULL, 1000, 5, NULL), ==, GOG_CLOUD_IN_SYNC);
  /* GOG's copy is gzipped: another size and checksum, the same save. */
  g_assert_cmpint (gog_cloud_compare (1000, 2319, "aa", 1000, 1828, "bb"), ==, GOG_CLOUD_IN_SYNC);
}


/* The fake home folder main() sets up, with its XDG folders under it. */
static gchar *home;

static void
make_dir (const char *path)
{
  g_assert_cmpint (g_mkdir_with_parents (path, 0755), ==, 0);
}

static void
test_linux_rule (void)
{
  gchar *install = g_build_filename (home, "Games", "G", NULL);
  GogCloudGame game = { 1, install, NULL, NULL, NULL };

  /* SDL's pref path: %APPDATA%\Org\Game on Windows, ~/.local/share/Org/Game here. */
  gchar *want = g_build_filename (g_get_user_data_dir (), "Org", "Game", NULL);
  gchar *path = gog_cloud_linux_rule ("<?APPLICATION_DATA_ROAMING?>\\Org\\Game", &game);
  g_assert_cmpstr (path, ==, want);
  g_free (path);
  /* Found in the case it has here. */
  make_dir (want);
  path = gog_cloud_linux_rule ("<?APPLICATION_DATA_ROAMING?>/org/GAME/", &game);
  g_assert_cmpstr (path, ==, want);
  g_free (path);
  g_free (want);

  /* Unity's persistent data path. */
  want = g_build_filename (g_get_user_config_dir (), "unity3d", "Studio", "Product", NULL);
  path = gog_cloud_linux_rule ("<?APPLICATION_DATA_LOCAL_LOW?>\\Studio\\Product", &game);
  g_assert_cmpstr (path, ==, want);
  g_free (path);
  g_free (want);

  /* Under the install folder, or its game folder when only that has it. */
  path = gog_cloud_linux_rule ("<?INSTALL?>\\Saves", &game);
  want = g_build_filename (install, "Saves", NULL);
  g_assert_cmpstr (path, ==, want);
  g_free (want);
  g_free (path);
  want = g_build_filename (install, "game", "Saves", NULL);
  make_dir (want);
  path = gog_cloud_linux_rule ("<?INSTALL?>\\Saves", &game);
  g_assert_cmpstr (path, ==, want);
  g_free (path);
  g_free (want);

  /* No rule, or not a folder of the game's own. */
  g_assert_null (gog_cloud_linux_rule ("<?DOCUMENTS?>\\My Games\\G", &game));
  g_assert_null (gog_cloud_linux_rule ("<?SAVED_GAMES?>\\G", &game));
  g_assert_null (gog_cloud_linux_rule ("C:\\ProgramData\\G", &game));
  g_assert_null (gog_cloud_linux_rule ("<?APPLICATION_DATA_ROAMING?>", &game));
  g_assert_null (gog_cloud_linux_rule ("<?APPLICATION_DATA_ROAMING?>\\", &game));
  g_assert_null (gog_cloud_linux_rule ("<?APPLICATION_DATA_ROAMING?>\\..\\..", &game));
  g_assert_null (gog_cloud_linux_rule ("<?APPLICATION_DATA_ROAMING?>\\Org\\.\\G", &game));
  g_assert_null (gog_cloud_linux_rule ("<?INSTALL?>\\..", &game));
  g_free (install);
}

static void
test_folder_usable (void)
{
  gchar *game = g_build_filename (g_get_user_data_dir (), "Org", "Game", NULL);
  g_assert_true (gog_cloud_folder_is_usable (game));
  g_free (game);
  gchar *saves = g_build_filename (home, "Games", "G", "Saves", NULL);
  g_assert_true (gog_cloud_folder_is_usable (saves));
  g_free (saves);

  /* Everything in it would be sent. */
  g_assert_false (gog_cloud_folder_is_usable ("/"));
  g_assert_false (gog_cloud_folder_is_usable ("/usr/.."));
  g_assert_false (gog_cloud_folder_is_usable ("relative/saves"));
  g_assert_false (gog_cloud_folder_is_usable (NULL));
  g_assert_false (gog_cloud_folder_is_usable (home));
  gchar *above = g_path_get_dirname (home);
  g_assert_false (gog_cloud_folder_is_usable (above));
  g_free (above);
  g_assert_false (gog_cloud_folder_is_usable (g_get_user_data_dir ()));
  g_assert_false (gog_cloud_folder_is_usable (g_get_user_config_dir ()));
  g_assert_false (gog_cloud_folder_is_usable (g_get_user_cache_dir ()));
  gchar *local = g_build_filename (home, ".local", NULL);
  g_assert_false (gog_cloud_folder_is_usable (local));
  g_free (local);
  gchar *slash = g_strconcat (home, "/", NULL);
  g_assert_false (gog_cloud_folder_is_usable (slash));
  g_free (slash);
}

static void
test_folders_file (void)
{
  gchar *file = g_build_filename (home, "cloud-folders.json", NULL);
  gchar *a = g_build_filename (home, "Saves A", NULL);
  gchar *b = g_build_filename (home, "Saves B", NULL);

  GHashTable *folders = gog_cloud_read_folders (file, 7);
  g_assert_cmpuint (g_hash_table_size (folders), ==, 0);
  g_hash_table_unref (folders);

  g_assert_true (gog_cloud_write_folder (file, 7, "saves", a, NULL));
  g_assert_true (gog_cloud_write_folder (file, 7, "settings", b, NULL));
  g_assert_true (gog_cloud_write_folder (file, 8, "saves", b, NULL));
  /* One that would send everything in the home folder is refused. */
  GError *error = NULL;
  g_assert_false (gog_cloud_write_folder (file, 7, "saves", home, &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  folders = gog_cloud_read_folders (file, 7);
  g_assert_cmpuint (g_hash_table_size (folders), ==, 2);
  g_assert_cmpstr (g_hash_table_lookup (folders, "saves"), ==, a);
  g_assert_cmpstr (g_hash_table_lookup (folders, "settings"), ==, b);
  g_hash_table_unref (folders);

  /* Forgetting one leaves the rest, and other games, as they were. */
  g_assert_true (gog_cloud_write_folder (file, 7, "saves", NULL, NULL));
  folders = gog_cloud_read_folders (file, 7);
  g_assert_cmpuint (g_hash_table_size (folders), ==, 1);
  g_assert_null (g_hash_table_lookup (folders, "saves"));
  g_hash_table_unref (folders);
  folders = gog_cloud_read_folders (file, 8);
  g_assert_cmpstr (g_hash_table_lookup (folders, "saves"), ==, b);
  g_hash_table_unref (folders);

  /* One edited by hand to somewhere unusable is left out. */
  gchar *text = g_strdup_printf ("{\"9\": {\"saves\": \"/\", \"x\": 3, \"ok\": \"%s\"}}", a);
  g_assert_true (g_file_set_contents (file, text, -1, NULL));
  g_free (text);
  folders = gog_cloud_read_folders (file, 9);
  g_assert_cmpuint (g_hash_table_size (folders), ==, 1);
  g_assert_cmpstr (g_hash_table_lookup (folders, "ok"), ==, a);
  g_hash_table_unref (folders);

  g_unlink (file);
  g_free (a);
  g_free (b);
  g_free (file);
}

static GogCloudLocation *
location_named (GPtrArray *locations, const char *name)
{
  for (guint i = 0; i < locations->len; i++)
    {
      GogCloudLocation *loc = g_ptr_array_index (locations, i);
      if (g_str_equal (loc->name, name))
        return loc;
    }
  return NULL;
}

static void
test_place_native (void)
{
  gchar *made = g_build_filename (g_get_user_data_dir (), "Placed", "Game", NULL);
  make_dir (made);
  gchar *mine = g_build_filename (home, "My Saves", NULL);
  GHashTable *chosen = g_hash_table_new (g_str_hash, g_str_equal);
  g_hash_table_insert (chosen, (gpointer) "picked", mine);
  /* Not one to use, even if the file says so. */
  g_hash_table_insert (chosen, (gpointer) "bad", (gpointer) "/");
  GogCloudGame game = { 1, "/games/g", NULL, NULL, chosen };
  gchar *templates[] = {
    "saves",   "<?APPLICATION_DATA_ROAMING?>\\Placed\\Game",
    "unity",   "<?APPLICATION_DATA_LOCAL_LOW?>\\Studio\\NotYet",
    "docs",    "<?DOCUMENTS?>\\My Games\\G",
    "picked",  "<?DOCUMENTS?>\\Picked",
    "bad",     "<?SAVED_GAMES?>\\Bad",
    NULL,
  };
  GPtrArray *locations = gog_cloud_place_locations (templates, &game);
  /* All of them, those without a folder too. */
  g_assert_cmpuint (locations->len, ==, 5);

  GogCloudLocation *loc = location_named (locations, "saves");
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_RULE);
  g_assert_cmpstr (loc->folder, ==, made);
  g_assert_cmpstr (loc->location, ==, "<?APPLICATION_DATA_ROAMING?>\\Placed\\Game");

  /* The rule's folder, which the game hasn't made: suggested only. */
  loc = location_named (locations, "unity");
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_NONE);
  g_assert_null (loc->folder);
  gchar *want = g_build_filename (g_get_user_config_dir (), "unity3d", "Studio", "NotYet", NULL);
  g_assert_cmpstr (loc->suggestion, ==, want);
  g_free (want);

  loc = location_named (locations, "docs");
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_NONE);
  g_assert_null (loc->folder);
  g_assert_null (loc->suggestion);

  loc = location_named (locations, "picked");
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_CHOSEN);
  g_assert_cmpstr (loc->folder, ==, mine);

  loc = location_named (locations, "bad");
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_NONE);
  g_assert_null (loc->folder);
  g_ptr_array_unref (locations);

  /* A choice wins over the rule's folder. */
  g_hash_table_insert (chosen, (gpointer) "saves", mine);
  locations = gog_cloud_place_locations (templates, &game);
  loc = location_named (locations, "saves");
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_CHOSEN);
  g_assert_cmpstr (loc->folder, ==, mine);
  g_ptr_array_unref (locations);

  g_hash_table_unref (chosen);
  g_free (mine);
  g_free (made);
}

static void
test_place_wine (void)
{
  gchar *pfx = g_build_filename (home, "pfx", NULL);
  gchar *roaming = g_build_filename (pfx, "drive_c", "users", "steamuser", "AppData", "Roaming", NULL);
  make_dir (roaming);
  GogCloudGame game = { 1, "/games/g", pfx, "steamuser", NULL };
  gchar *templates[] = { "saves", "<?APPLICATION_DATA_ROAMING?>\\G",
                         "odd", "<?HOME?>\\G",
                         /* Whole folders, whose contents would all be sent. */
                         "game", "<?INSTALL?>",
                         "docs", "<?DOCUMENTS?>",
                         "roaming", "<?APPLICATION_DATA_ROAMING?>\\",
                         "up", "<?APPLICATION_DATA_ROAMING?>\\..\\..",
                         "drive", "C:\\..\\..",
                         "users", "C:\\users",
                         NULL };
  for (guint i = 0; i < 7; i++)
    g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*can't place*");
  GPtrArray *locations = gog_cloud_place_locations (templates, &game);
  g_test_assert_expected_messages ();
  /* A prefix has no place for one it can't resolve. */
  g_assert_cmpuint (locations->len, ==, 1);
  GogCloudLocation *loc = g_ptr_array_index (locations, 0);
  g_assert_cmpint (loc->source, ==, GOG_CLOUD_FOLDER_PREFIX);
  gchar *want = g_build_filename (roaming, "G", NULL);
  g_assert_cmpstr (loc->folder, ==, want);
  g_free (want);
  g_ptr_array_unref (locations);
  g_free (roaming);
  g_free (pfx);
}

static void
test_merge (void)
{
  gchar *folder = g_build_filename (home, "Merge", NULL);
  make_dir (folder);
  gchar *local = g_build_filename (folder, "local.sav", NULL);
  g_assert_true (g_file_set_contents (local, "here", -1, NULL));
  /* Half-fetched ones are not saves. */
  gchar *untimed = g_build_filename (folder, "untimed.sav", NULL);
  g_assert_true (g_file_set_contents (untimed, "old", -1, NULL));
  g_free (untimed);
  gchar *part = g_build_filename (folder, "x.sav.gog-manager-part", NULL);
  g_assert_true (g_file_set_contents (part, "", -1, NULL));

  GPtrArray *locations = g_ptr_array_new_with_free_func ((GDestroyNotify) gog_cloud_location_free);
  GogCloudLocation *placed = g_new0 (GogCloudLocation, 1);
  placed->name = g_strdup ("saves");
  placed->folder = g_strdup (folder);
  placed->source = GOG_CLOUD_FOLDER_RULE;
  g_ptr_array_add (locations, placed);
  GogCloudLocation *unplaced = g_new0 (GogCloudLocation, 1);
  unplaced->name = g_strdup ("docs");
  unplaced->source = GOG_CLOUD_FOLDER_NONE;
  g_ptr_array_add (locations, unplaced);

  GPtrArray *files = gog_cloud_merge_local (
      gog_cloud_parse_listing (
          "[{\"name\": \"saves/cloud.sav\", \"bytes\": 3, \"last_modified\": \"2026-10-01T12:00:00+00:00\"},"
          " {\"name\": \"docs/doc.sav\", \"bytes\": 3, \"last_modified\": \"2026-10-01T12:00:00+00:00\"},"
          " {\"name\": \"gone/old.sav\", \"bytes\": 3, \"last_modified\": \"2026-10-01T12:00:00+00:00\"},"
          " {\"name\": \"saves/untimed.sav\", \"bytes\": 3}]"),
      locations);
  g_assert_cmpuint (files->len, ==, 5);
  GogCloudFile *f = g_ptr_array_index (files, 0);
  g_assert_cmpstr (f->name, ==, "docs/doc.sav");
  g_assert_cmpint (f->state, ==, GOG_CLOUD_NO_FOLDER);
  g_assert_null (f->local_path);
  f = g_ptr_array_index (files, 1);
  g_assert_cmpstr (f->name, ==, "gone/old.sav");
  g_assert_cmpint (f->state, ==, GOG_CLOUD_NO_FOLDER);
  f = g_ptr_array_index (files, 2);
  g_assert_cmpstr (f->name, ==, "saves/cloud.sav");
  g_assert_cmpint (f->state, ==, GOG_CLOUD_ONLY_ON_GOG);
  gchar *want = g_build_filename (folder, "cloud.sav", NULL);
  g_assert_cmpstr (f->local_path, ==, want);
  g_free (want);
  f = g_ptr_array_index (files, 3);
  g_assert_cmpstr (f->name, ==, "saves/local.sav");
  g_assert_cmpint (f->state, ==, GOG_CLOUD_ONLY_HERE);
  g_assert_cmpstr (f->local_path, ==, local);
  g_assert_cmpuint (f->local_size, ==, 4);
  /* GOG gave no time: fetching GOG's (this one kept in the backups) is
   * the way back, sending this one would lose GOG's. */
  f = g_ptr_array_index (files, 4);
  g_assert_cmpstr (f->name, ==, "saves/untimed.sav");
  g_assert_true (f->on_cloud);
  g_assert_cmpint (f->state, ==, GOG_CLOUD_NEWER_ON_GOG);
  g_ptr_array_unref (files);
  g_ptr_array_unref (locations);
  g_free (part);
  g_free (local);
  g_free (folder);
}

int
main (int argc, char *argv[])
{
  /* A home of its own, set before GLib reads where things are. */
  home = g_dir_make_tmp ("gog-cloud-home-XXXXXX", NULL);
  g_assert_nonnull (home);
  struct { const char *var, *dir; } xdg[] = {
    { "XDG_DATA_HOME", ".local/share" }, { "XDG_CONFIG_HOME", ".config" },
    { "XDG_CACHE_HOME", ".cache" }, { "XDG_STATE_HOME", ".local/state" },
  };
  g_setenv ("HOME", home, TRUE);
  for (guint i = 0; i < G_N_ELEMENTS (xdg); i++)
    {
      gchar *dir = g_build_filename (home, xdg[i].dir, NULL);
      g_setenv (xdg[i].var, dir, TRUE);
      g_free (dir);
    }
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/cloud/builds", test_builds);
  g_test_add_func ("/cloud/manifest", test_manifest);
  g_test_add_func ("/cloud/locations", test_locations);
  g_test_add_func ("/cloud/resolve", test_resolve);
  g_test_add_func ("/cloud/listing", test_listing);
  g_test_add_func ("/cloud/compare", test_compare);
  g_test_add_func ("/cloud/linux-rule", test_linux_rule);
  g_test_add_func ("/cloud/folder-usable", test_folder_usable);
  g_test_add_func ("/cloud/folders-file", test_folders_file);
  g_test_add_func ("/cloud/place-native", test_place_native);
  g_test_add_func ("/cloud/place-wine", test_place_wine);
  g_test_add_func ("/cloud/merge", test_merge);
  int result = g_test_run ();

  gchar *rm[] = { (gchar *) "rm", (gchar *) "-rf", home, NULL };
  g_spawn_sync (NULL, rm, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL);
  g_free (home);
  return result;
}
