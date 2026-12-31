/* SPDX-License-Identifier: MIT */

#include "ga-dbus-menu.h"
#include "ga-test.h"

#define MENU_PATH "/StatusNotifierItem/Menu"
#define MENU_IFACE "com.canonical.dbusmenu"

/* Their ids are 1 to 4. */
static const GaMenuEntry entries[] = {
	{ "profile", "The Octocat (octo)", TRUE, GA_MENU_MARK_ON },
	{ NULL, NULL, TRUE, GA_MENU_MARK_NONE },
	{ "open", "Open Git Accounts", TRUE, GA_MENU_MARK_NONE },
	{ "later", "Not Yet", FALSE, GA_MENU_MARK_OFF },
};

typedef struct {
	GaTestBus *bus;
	GaDbusMenu *menu;
	GPtrArray *activated;	/* the action of each "activated" */
	GArray *revisions;	/* of each LayoutUpdated */
	guint subscription;
} Fixture;

static void
activated_cb (GaDbusMenu *menu,
	      const char *action,
	      Fixture *f)
{
	g_ptr_array_add (f->activated, g_strdup (action));
}

static void
layout_updated_cb (GDBusConnection *connection,
		   const char *sender,
		   const char *path,
		   const char *interface,
		   const char *signal,
		   GVariant *parameters,
		   gpointer data)
{
	Fixture *f = data;
	guint32 revision;
	gint32 parent;

	g_variant_get (parameters, "(ui)", &revision, &parent);
	g_assert_cmpint (parent, ==, 0);
	g_array_append_val (f->revisions, revision);
}

static void
set_up (Fixture *f,
	gconstpointer data)
{
	g_autoptr(GError) error = NULL;

	f->bus = ga_test_bus_new ();
	f->activated = g_ptr_array_new_with_free_func (g_free);
	f->revisions = g_array_new (FALSE, FALSE, sizeof (guint32));
	f->menu = ga_dbus_menu_new ();
	g_signal_connect (f->menu, "activated", G_CALLBACK (activated_cb), f);
	ga_dbus_menu_set_entries (f->menu, entries, G_N_ELEMENTS (entries));
	g_assert_true (ga_dbus_menu_export (f->menu, f->bus->app, MENU_PATH, &error));
	g_assert_no_error (error);
	f->subscription =
		g_dbus_connection_signal_subscribe (f->bus->bar, g_dbus_connection_get_unique_name (f->bus->app),
						    MENU_IFACE, "LayoutUpdated", MENU_PATH, NULL,
						    G_DBUS_SIGNAL_FLAGS_NONE, layout_updated_cb, f, NULL);
	ga_test_bus_settle (f->bus);
}

static void
tear_down (Fixture *f,
	   gconstpointer data)
{
	g_dbus_connection_signal_unsubscribe (f->bus->bar, f->subscription);
	g_object_unref (f->menu);
	ga_test_bus_free (f->bus);
	g_ptr_array_unref (f->activated);
	g_array_unref (f->revisions);
}

/* The bar calls the menu. */
static GVariant *
call (Fixture *f,
      const char *method,
      GVariant *parameters,
      GError **error)
{
	return ga_test_bus_call (f->bus->bar, g_dbus_connection_get_unique_name (f->bus->app), MENU_PATH,
				 MENU_IFACE, method, parameters, error);
}

static GVariant *
get_layout (Fixture *f,
	    gint32 parent,
	    gint32 depth,
	    const char *const *names,
	    guint32 *revision)
{
	static const char *const all[] = { NULL };
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply =
		call (f, "GetLayout", g_variant_new ("(ii^as)", parent, depth, names != NULL ? names : all), &error);
	GVariant *node;
	guint32 found;

	g_assert_no_error (error);
	g_variant_get (reply, "(u@(ia{sv}av))", &found, &node);
	if (revision != NULL)
		*revision = found;
	return node;
}

static gint32
node_id (GVariant *node)
{
	gint32 id;

	g_variant_get_child (node, 0, "i", &id);
	return id;
}

static gsize
node_n_properties (GVariant *node)
{
	g_autoptr(GVariant) properties = g_variant_get_child_value (node, 1);

	return g_variant_n_children (properties);
}

/* NULL when the node has no such property. */
static GVariant *
node_property (GVariant *node,
	       const char *name)
{
	g_autoptr(GVariant) properties = g_variant_get_child_value (node, 1);

	return g_variant_lookup_value (properties, name, NULL);
}

static void
assert_string (GVariant *node,
	       const char *name,
	       const char *expected)
{
	g_autoptr(GVariant) value = node_property (node, name);

	if (expected == NULL) {
		g_assert_null (value);
		return;
	}
	g_assert_nonnull (value);
	g_assert_cmpstr (g_variant_get_string (value, NULL), ==, expected);
}

static void
assert_boolean (GVariant *node,
		const char *name,
		gboolean expected)
{
	g_autoptr(GVariant) value = node_property (node, name);

	g_assert_nonnull (value);
	g_assert_true (g_variant_get_boolean (value) == expected);
}

static void
assert_int (GVariant *node,
	    const char *name,
	    gint32 expected)
{
	g_autoptr(GVariant) value = node_property (node, name);

	g_assert_nonnull (value);
	g_assert_cmpint (g_variant_get_int32 (value), ==, expected);
}

static gsize
node_n_children (GVariant *node)
{
	g_autoptr(GVariant) children = g_variant_get_child_value (node, 2);

	return g_variant_n_children (children);
}

static GVariant *
node_child (GVariant *node,
	    gsize i)
{
	g_autoptr(GVariant) children = g_variant_get_child_value (node, 2);
	g_autoptr(GVariant) boxed = g_variant_get_child_value (children, i);

	return g_variant_get_variant (boxed);
}

static void
click (Fixture *f,
       gint32 id,
       const char *event,
       GError **error)
{
	g_autoptr(GVariant) reply =
		call (f, "Event", g_variant_new ("(isvu)", id, event, g_variant_new_int32 (0), (guint32) 0), error);
}

static void
test_layout (Fixture *f,
	     gconstpointer data)
{
	guint32 revision = 0;
	g_autoptr(GVariant) root = get_layout (f, 0, -1, NULL, &revision);
	g_autoptr(GVariant) profile = NULL;
	g_autoptr(GVariant) separator = NULL;
	g_autoptr(GVariant) open = NULL;
	g_autoptr(GVariant) later = NULL;

	g_assert_cmpuint (revision, >, 0);
	g_assert_cmpint (node_id (root), ==, 0);
	assert_string (root, "children-display", "submenu");
	g_assert_cmpuint (node_n_children (root), ==, 4);

	profile = node_child (root, 0);
	g_assert_cmpint (node_id (profile), ==, 1);
	assert_string (profile, "label", "The Octocat (octo)");
	assert_boolean (profile, "enabled", TRUE);
	assert_boolean (profile, "visible", TRUE);
	assert_string (profile, "toggle-type", "radio");
	assert_int (profile, "toggle-state", 1);
	assert_string (profile, "type", NULL);
	g_assert_cmpuint (node_n_children (profile), ==, 0);

	separator = node_child (root, 1);
	g_assert_cmpint (node_id (separator), ==, 2);
	assert_string (separator, "type", "separator");
	assert_string (separator, "label", NULL);

	open = node_child (root, 2);
	g_assert_cmpint (node_id (open), ==, 3);
	assert_string (open, "label", "Open Git Accounts");
	assert_string (open, "toggle-type", NULL);

	later = node_child (root, 3);
	g_assert_cmpint (node_id (later), ==, 4);
	assert_boolean (later, "enabled", FALSE);
	assert_string (later, "toggle-type", "radio");
	assert_int (later, "toggle-state", 0);
}

/* The bar asks first for two properties alone, and for one level. */
static void
test_layout_asked (Fixture *f,
		   gconstpointer data)
{
	static const char *const names[] = { "type", "children-display", NULL };
	g_autoptr(GVariant) root = get_layout (f, 0, -1, names, NULL);
	g_autoptr(GVariant) profile = node_child (root, 0);
	g_autoptr(GVariant) separator = node_child (root, 1);
	g_autoptr(GVariant) flat = get_layout (f, 0, 0, NULL, NULL);
	g_autoptr(GVariant) one = get_layout (f, 3, -1, NULL, NULL);
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) missing = NULL;

	g_assert_cmpuint (node_n_properties (root), ==, 1);
	g_assert_cmpuint (node_n_properties (profile), ==, 0);
	g_assert_cmpuint (node_n_properties (separator), ==, 1);
	assert_string (separator, "type", "separator");

	g_assert_cmpuint (node_n_children (flat), ==, 0);
	assert_string (flat, "children-display", "submenu");

	g_assert_cmpint (node_id (one), ==, 3);
	assert_string (one, "label", "Open Git Accounts");

	missing = call (f, "GetLayout", g_variant_new ("(ii^as)", 99, -1, names + 2), &error);
	g_assert_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
	g_assert_null (missing);
}

static void
test_update (Fixture *f,
	     gconstpointer data)
{
	static const GaMenuEntry signed_out[] = {
		{ "sign-in", "Sign In…", TRUE, GA_MENU_MARK_NONE },
		{ "quit", "Quit", TRUE, GA_MENU_MARK_NONE },
	};
	guint32 before = 0, after = 0;
	g_autoptr(GVariant) old = get_layout (f, 0, -1, NULL, &before);
	g_autoptr(GVariant) root = NULL;
	g_autoptr(GVariant) first = NULL;

	/* The same entries: nothing is sent. */
	ga_dbus_menu_set_entries (f->menu, entries, G_N_ELEMENTS (entries));
	ga_test_bus_settle (f->bus);
	g_assert_cmpuint (f->revisions->len, ==, 0);

	ga_dbus_menu_set_entries (f->menu, signed_out, G_N_ELEMENTS (signed_out));
	ga_test_bus_settle (f->bus);
	g_assert_cmpuint (f->revisions->len, ==, 1);
	g_assert_cmpuint (g_array_index (f->revisions, guint32, 0), >, before);

	root = get_layout (f, 0, -1, NULL, &after);
	g_assert_cmpuint (after, ==, g_array_index (f->revisions, guint32, 0));
	g_assert_cmpuint (node_n_children (root), ==, 2);
	first = node_child (root, 0);
	assert_string (first, "label", "Sign In…");

	/* One changed mark is a change. */
	{
		GaMenuEntry marked[G_N_ELEMENTS (signed_out)];

		memcpy (marked, signed_out, sizeof marked);
		marked[0].mark = GA_MENU_MARK_ON;
		ga_dbus_menu_set_entries (f->menu, marked, G_N_ELEMENTS (marked));
		ga_test_bus_settle (f->bus);
		g_assert_cmpuint (f->revisions->len, ==, 2);
	}
}

/* A click that the bar sent for the menu it was showing does not reach an
 * entry of the menu that replaced it. */
static void
test_stale_click (Fixture *f,
		  gconstpointer data)
{
	static const GaMenuEntry other[] = {
		{ "sign-in", "Sign In…", TRUE, GA_MENU_MARK_NONE },
		{ NULL, NULL, TRUE, GA_MENU_MARK_NONE },
		{ "quit", "Quit", TRUE, GA_MENU_MARK_NONE },
	};
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) root = NULL;
	g_autoptr(GVariant) quit = NULL;

	ga_dbus_menu_set_entries (f->menu, other, G_N_ELEMENTS (other));
	click (f, 3, "clicked", &error);
	g_assert_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
	g_assert_cmpuint (f->activated->len, ==, 0);
	g_clear_error (&error);

	root = get_layout (f, 0, -1, NULL, NULL);
	quit = node_child (root, 2);
	g_assert_cmpint (node_id (quit), >, 4);
	click (f, node_id (quit), "clicked", &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activated->len, ==, 1);
	g_assert_cmpstr (f->activated->pdata[0], ==, "quit");
}

static void
test_click (Fixture *f,
	    gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = NULL;
	g_autoptr(GVariant) failed = NULL;
	GVariantBuilder events;

	click (f, 3, "clicked", &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activated->len, ==, 1);
	g_assert_cmpstr (f->activated->pdata[0], ==, "open");

	/* What the bar also sends: it opened the menu, and the pointer is on an entry. */
	click (f, 0, "opened", &error);
	g_assert_no_error (error);
	click (f, 3, "hovered", &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activated->len, ==, 1);

	g_variant_builder_init (&events, G_VARIANT_TYPE ("a(isvu)"));
	g_variant_builder_add (&events, "(isvu)", 1, "clicked", g_variant_new_int32 (0), (guint32) 0);
	g_variant_builder_add (&events, "(isvu)", 99, "clicked", g_variant_new_int32 (0), (guint32) 0);
	reply = call (f, "EventGroup", g_variant_new ("(a(isvu))", &events), &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activated->len, ==, 2);
	g_assert_cmpstr (f->activated->pdata[1], ==, "profile");
	failed = g_variant_get_child_value (reply, 0);
	g_assert_cmpuint (g_variant_n_children (failed), ==, 1);
	{
		gint32 id;

		g_variant_get_child (failed, 0, "i", &id);
		g_assert_cmpint (id, ==, 99);
	}
}

static void
test_bad_click (Fixture *f,
		gconstpointer data)
{
	g_autoptr(GError) error = NULL;

	click (f, 99, "clicked", &error);
	g_assert_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
	g_clear_error (&error);

	/* A separator, and an entry that cannot be chosen. */
	click (f, 2, "clicked", &error);
	g_assert_no_error (error);
	click (f, 4, "clicked", &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activated->len, ==, 0);
}

static void
test_about_to_show (Fixture *f,
		    gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = call (f, "AboutToShow", g_variant_new ("(i)", 0), &error);
	g_autoptr(GVariant) group = NULL;
	g_autoptr(GVariant) updates = NULL;
	g_autoptr(GVariant) failed = NULL;
	GVariantBuilder ids;
	gboolean update = TRUE;

	g_assert_no_error (error);
	g_variant_get (reply, "(b)", &update);
	g_assert_false (update);

	g_variant_builder_init (&ids, G_VARIANT_TYPE ("ai"));
	g_variant_builder_add (&ids, "i", 0);
	g_variant_builder_add (&ids, "i", 99);
	group = call (f, "AboutToShowGroup", g_variant_new ("(ai)", &ids), &error);
	g_assert_no_error (error);
	updates = g_variant_get_child_value (group, 0);
	failed = g_variant_get_child_value (group, 1);
	g_assert_cmpuint (g_variant_n_children (updates), ==, 0);
	g_assert_cmpuint (g_variant_n_children (failed), ==, 1);
}

static void
test_group_properties (Fixture *f,
		       gconstpointer data)
{
	static const char *const label[] = { "label", NULL };
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = NULL;
	g_autoptr(GVariant) some = NULL;
	g_autoptr(GVariant) first = NULL;
	g_autoptr(GVariant) everything = NULL;
	g_autoptr(GVariant) all = NULL;
	GVariantBuilder ids;
	gint32 id;
	g_autoptr(GVariant) properties = NULL;
	const char *text = NULL;

	g_variant_builder_init (&ids, G_VARIANT_TYPE ("ai"));
	g_variant_builder_add (&ids, "i", 1);
	g_variant_builder_add (&ids, "i", 3);
	g_variant_builder_add (&ids, "i", 99);
	reply = call (f, "GetGroupProperties", g_variant_new ("(ai^as)", &ids, label), &error);
	g_assert_no_error (error);
	some = g_variant_get_child_value (reply, 0);
	g_assert_cmpuint (g_variant_n_children (some), ==, 2);
	first = g_variant_get_child_value (some, 0);
	g_variant_get (first, "(i@a{sv})", &id, &properties);
	g_assert_cmpint (id, ==, 1);
	g_assert_cmpuint (g_variant_n_children (properties), ==, 1);
	g_assert_true (g_variant_lookup (properties, "label", "&s", &text));
	g_assert_cmpstr (text, ==, "The Octocat (octo)");

	/* No ids: every one, the root too. No names: every property. */
	g_variant_builder_init (&ids, G_VARIANT_TYPE ("ai"));
	everything = call (f, "GetGroupProperties", g_variant_new ("(ai^as)", &ids, label + 1), &error);
	g_assert_no_error (error);
	all = g_variant_get_child_value (everything, 0);
	g_assert_cmpuint (g_variant_n_children (all), ==, 5);
}

static void
test_property (Fixture *f,
	       gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = call (f, "GetProperty", g_variant_new ("(is)", 1, "label"), &error);
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GVariant) missing = NULL;
	g_autoptr(GVariant) nobody = NULL;

	g_assert_no_error (error);
	g_variant_get (reply, "(v)", &value);
	g_assert_cmpstr (g_variant_get_string (value, NULL), ==, "The Octocat (octo)");

	missing = call (f, "GetProperty", g_variant_new ("(is)", 1, "icon-name"), &error);
	g_assert_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
	g_clear_error (&error);
	nobody = call (f, "GetProperty", g_variant_new ("(is)", 99, "label"), &error);
	g_assert_error (error, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS);
}

static void
test_version (Fixture *f,
	      gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply =
		ga_test_bus_call (f->bus->bar, g_dbus_connection_get_unique_name (f->bus->app), MENU_PATH,
				  "org.freedesktop.DBus.Properties", "GetAll", g_variant_new ("(s)", MENU_IFACE),
				  &error);
	g_autoptr(GVariant) properties = NULL;
	guint32 version = 0;
	const char *text = NULL;

	g_assert_no_error (error);
	properties = g_variant_get_child_value (reply, 0);
	g_assert_true (g_variant_lookup (properties, "Version", "u", &version));
	g_assert_cmpuint (version, ==, 3);
	g_assert_true (g_variant_lookup (properties, "Status", "&s", &text));
	g_assert_cmpstr (text, ==, "normal");
	g_assert_true (g_variant_lookup (properties, "TextDirection", "&s", &text));
	g_assert_cmpstr (text, ==, "ltr");
}

/* In a label "_" marks the next letter as the one to press. A name is not
 * to lose its own. */
static void
test_underscore (Fixture *f,
		 gconstpointer data)
{
	static const GaMenuEntry named[] = {
		{ "profile", "my_work (octo_cat)", TRUE, GA_MENU_MARK_NONE },
	};
	g_autoptr(GVariant) root = NULL;
	g_autoptr(GVariant) first = NULL;

	ga_dbus_menu_set_entries (f->menu, named, G_N_ELEMENTS (named));
	root = get_layout (f, 0, -1, NULL, NULL);
	first = node_child (root, 0);
	assert_string (first, "label", "my__work (octo__cat)");
}

static void
test_unexport (Fixture *f,
	       gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = NULL;

	ga_dbus_menu_unexport (f->menu);
	reply = call (f, "AboutToShow", g_variant_new ("(i)", 0), &error);
	g_assert_null (reply);
	g_assert_nonnull (error);
	g_clear_error (&error);

	/* Entries can change while it is not on the bus, and it can come back. */
	ga_dbus_menu_set_entries (f->menu, entries, 1);
	g_assert_true (ga_dbus_menu_export (f->menu, f->bus->app, MENU_PATH, &error));
	g_assert_no_error (error);
	reply = call (f, "AboutToShow", g_variant_new ("(i)", 0), &error);
	g_assert_no_error (error);
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_dbus_unset ();

#define ADD(path, function) g_test_add (path, Fixture, NULL, set_up, function, tear_down)
	ADD ("/menu/layout", test_layout);
	ADD ("/menu/layout-asked", test_layout_asked);
	ADD ("/menu/update", test_update);
	ADD ("/menu/stale-click", test_stale_click);
	ADD ("/menu/click", test_click);
	ADD ("/menu/bad-click", test_bad_click);
	ADD ("/menu/about-to-show", test_about_to_show);
	ADD ("/menu/group-properties", test_group_properties);
	ADD ("/menu/property", test_property);
	ADD ("/menu/version", test_version);
	ADD ("/menu/underscore", test_underscore);
	ADD ("/menu/unexport", test_unexport);
#undef ADD
	return g_test_run ();
}
