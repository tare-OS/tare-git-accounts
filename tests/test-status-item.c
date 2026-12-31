/* SPDX-License-Identifier: MIT */

#include "ga-status-item.h"
#include "ga-test.h"

#define WATCHER_NAME "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"
#define ITEM_PATH "/StatusNotifierItem"
#define ITEM_IFACE "org.kde.StatusNotifierItem"

static const char watcher_xml[] =
	"<node><interface name='" WATCHER_NAME "'>"
	"<method name='RegisterStatusNotifierItem'><arg type='s' name='service' direction='in'/></method>"
	"</interface></node>";

typedef struct {
	GaTestBus *bus;
	GaStatusItem *item;
	guint watcher_notifies;
	guint registered_notifies;
	guint activations;

	/* The stand-in for the top bar's watcher, on the bar's connection. */
	GDBusNodeInfo *watcher_info;
	guint watcher_object;
	guint watcher_owner;
	gboolean watcher_owns;
	gboolean watcher_refuses;
	gboolean watcher_holds;	/* it answers when watcher_answer () says so */
	GPtrArray *held;
	GPtrArray *senders;	/* of each RegisterStatusNotifierItem */
	GPtrArray *services;
	GPtrArray *statuses;	/* of each NewStatus that the bar heard */
	guint status_heard;
} Fixture;

static void
watcher_call (GDBusConnection *connection,
	      const char *sender,
	      const char *path,
	      const char *interface,
	      const char *method,
	      GVariant *parameters,
	      GDBusMethodInvocation *invocation,
	      gpointer data)
{
	Fixture *f = data;
	const char *service;

	g_assert_cmpstr (method, ==, "RegisterStatusNotifierItem");
	g_variant_get (parameters, "(&s)", &service);
	g_ptr_array_add (f->senders, g_strdup (sender));
	g_ptr_array_add (f->services, g_strdup (service));
	if (f->watcher_holds)
		g_ptr_array_add (f->held, invocation);
	else if (f->watcher_refuses)
		g_dbus_method_invocation_return_error_literal (invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "No.");
	else
		g_dbus_method_invocation_return_value (invocation, NULL);
}

static const GDBusInterfaceVTable watcher_vtable = { .method_call = watcher_call };

static void
watcher_acquired (GDBusConnection *connection,
		  const char *name,
		  gpointer data)
{
	((Fixture *) data)->watcher_owns = TRUE;
}

static gboolean
watcher_is_up (gpointer data)
{
	return ((Fixture *) data)->watcher_owns;
}

static void
watcher_up (Fixture *f)
{
	g_autoptr(GError) error = NULL;

	f->watcher_object =
		g_dbus_connection_register_object (f->bus->bar, WATCHER_PATH, f->watcher_info->interfaces[0],
						   &watcher_vtable, f, NULL, &error);
	g_assert_no_error (error);
	f->watcher_owner = g_bus_own_name_on_connection (f->bus->bar, WATCHER_NAME, G_BUS_NAME_OWNER_FLAGS_NONE,
							 watcher_acquired, NULL, f, NULL);
	g_assert_true (ga_test_wait (watcher_is_up, f, 10000));
}

static void
watcher_answer (Fixture *f)
{
	for (guint i = 0; i < f->held->len; i++)
		g_dbus_method_invocation_return_value (f->held->pdata[i], NULL);
	g_ptr_array_set_size (f->held, 0);
}

static void
watcher_down (Fixture *f)
{
	if (f->watcher_owner == 0)
		return;
	g_bus_unown_name (f->watcher_owner);
	g_dbus_connection_unregister_object (f->bus->bar, f->watcher_object);
	f->watcher_owner = 0;
	f->watcher_owns = FALSE;
}

static void
notify_cb (GaStatusItem *item,
	   GParamSpec *pspec,
	   Fixture *f)
{
	if (g_str_equal (pspec->name, "registered"))
		f->registered_notifies++;
	else if (g_str_equal (pspec->name, "watcher-present"))
		f->watcher_notifies++;
}

static void
activate_cb (GaStatusItem *item,
	     Fixture *f)
{
	f->activations++;
}

static void
new_status_cb (GDBusConnection *connection,
	       const char *sender,
	       const char *path,
	       const char *interface,
	       const char *name,
	       GVariant *parameters,
	       gpointer data)
{
	Fixture *f = data;
	char *status = NULL;

	g_variant_get (parameters, "(s)", &status);
	g_ptr_array_add (f->statuses, status);
}

static void
set_up (Fixture *f,
	gconstpointer data)
{
	f->bus = ga_test_bus_new ();
	f->statuses = g_ptr_array_new_with_free_func (g_free);
	f->status_heard =
		g_dbus_connection_signal_subscribe (f->bus->bar, g_dbus_connection_get_unique_name (f->bus->app),
						    ITEM_IFACE, "NewStatus", ITEM_PATH, NULL,
						    G_DBUS_SIGNAL_FLAGS_NONE, new_status_cb, f, NULL);
	f->senders = g_ptr_array_new_with_free_func (g_free);
	f->services = g_ptr_array_new_with_free_func (g_free);
	f->held = g_ptr_array_new ();
	f->watcher_info = g_dbus_node_info_new_for_xml (watcher_xml, NULL);
	g_assert_nonnull (f->watcher_info);
	f->item = ga_status_item_new (f->bus->app, "dev.tareos.GitAccounts", "dev.tareos.GitAccounts-symbolic",
				      "/opt/icons", "Git Accounts");
	g_signal_connect (f->item, "notify", G_CALLBACK (notify_cb), f);
	g_signal_connect (f->item, "activate", G_CALLBACK (activate_cb), f);
}

static void
tear_down (Fixture *f,
	   gconstpointer data)
{
	g_clear_object (&f->item);
	watcher_answer (f);
	watcher_down (f);
	g_dbus_connection_signal_unsubscribe (f->bus->bar, f->status_heard);
	ga_test_bus_free (f->bus);
	g_ptr_array_unref (f->statuses);
	g_ptr_array_unref (f->held);
	g_dbus_node_info_unref (f->watcher_info);
	g_ptr_array_unref (f->senders);
	g_ptr_array_unref (f->services);
}

static gboolean
is_registered (gpointer data)
{
	return ga_status_item_get_registered (((Fixture *) data)->item);
}

static gboolean
is_not_registered (gpointer data)
{
	Fixture *f = data;

	return !ga_status_item_get_registered (f->item) && !ga_status_item_get_watcher_present (f->item);
}

/* The bar calls the item. */
static GVariant *
call (Fixture *f,
      const char *interface,
      const char *method,
      GVariant *parameters,
      GError **error)
{
	return ga_test_bus_call (f->bus->bar, g_dbus_connection_get_unique_name (f->bus->app), ITEM_PATH,
				 interface, method, parameters, error);
}

static void
assert_item_is_there (Fixture *f,
		      gboolean there)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply =
		call (f, "org.freedesktop.DBus.Properties", "GetAll", g_variant_new ("(s)", ITEM_IFACE), &error);

	if (there) {
		g_assert_no_error (error);
		g_assert_nonnull (reply);
	} else {
		g_assert_nonnull (error);
		g_assert_true (error->domain == G_DBUS_ERROR);
		g_assert_null (reply);
	}
}

static void
assert_status (Fixture *f,
	       const char *expected)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = call (f, "org.freedesktop.DBus.Properties", "Get",
					  g_variant_new ("(ss)", ITEM_IFACE, "Status"), &error);
	g_autoptr(GVariant) value = NULL;

	g_assert_no_error (error);
	g_variant_get (reply, "(v)", &value);
	g_assert_cmpstr (g_variant_get_string (value, NULL), ==, expected);
}

static void
test_no_watcher (Fixture *f,
		 gconstpointer data)
{
	g_assert_false (ga_status_item_get_registered (f->item));
	ga_status_item_set_enabled (f->item, TRUE);
	ga_test_bus_settle (f->bus);

	g_assert_false (ga_status_item_get_watcher_present (f->item));
	g_assert_false (ga_status_item_get_registered (f->item));
	g_assert_cmpuint (f->registered_notifies, ==, 0);
	assert_item_is_there (f, FALSE);
}

static void
test_register (Fixture *f,
	       gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = NULL;
	g_autoptr(GVariant) properties = NULL;
	g_autoptr(GVariant) tooltip = NULL;
	g_autoptr(GVariant) layout = NULL;
	const char *text = NULL;
	gboolean is_menu = TRUE;

	watcher_up (f);
	ga_status_item_set_enabled (f->item, TRUE);
	g_assert_true (ga_test_wait (is_registered, f, 10000));
	ga_test_bus_settle (f->bus);

	g_assert_true (ga_status_item_get_watcher_present (f->item));
	g_assert_cmpuint (f->services->len, ==, 1);
	g_assert_cmpstr (f->services->pdata[0], ==, ITEM_PATH);
	g_assert_cmpstr (f->senders->pdata[0], ==, g_dbus_connection_get_unique_name (f->bus->app));
	g_assert_cmpuint (f->registered_notifies, ==, 1);

	reply = call (f, "org.freedesktop.DBus.Properties", "GetAll", g_variant_new ("(s)", ITEM_IFACE), &error);
	g_assert_no_error (error);
	properties = g_variant_get_child_value (reply, 0);
	g_assert_true (g_variant_lookup (properties, "Category", "&s", &text));
	g_assert_cmpstr (text, ==, "ApplicationStatus");
	g_assert_true (g_variant_lookup (properties, "Id", "&s", &text));
	g_assert_cmpstr (text, ==, "dev.tareos.GitAccounts");
	g_assert_true (g_variant_lookup (properties, "Title", "&s", &text));
	g_assert_cmpstr (text, ==, "Git Accounts");
	g_assert_true (g_variant_lookup (properties, "Status", "&s", &text));
	g_assert_cmpstr (text, ==, "Active");
	g_assert_true (g_variant_lookup (properties, "IconName", "&s", &text));
	g_assert_cmpstr (text, ==, "dev.tareos.GitAccounts-symbolic");
	g_assert_true (g_variant_lookup (properties, "IconThemePath", "&s", &text));
	g_assert_cmpstr (text, ==, "/opt/icons");
	g_assert_true (g_variant_lookup (properties, "Menu", "&o", &text));
	g_assert_cmpstr (text, ==, ITEM_PATH "/Menu");
	g_assert_true (g_variant_lookup (properties, "ItemIsMenu", "b", &is_menu));
	g_assert_false (is_menu);
	tooltip = g_variant_lookup_value (properties, "ToolTip", G_VARIANT_TYPE ("(sa(iiay)ss)"));
	g_assert_nonnull (tooltip);
	g_variant_get_child (tooltip, 2, "&s", &text);
	g_assert_cmpstr (text, ==, "Git Accounts");

	/* The menu is where the item says. */
	layout = ga_test_bus_call (f->bus->bar, g_dbus_connection_get_unique_name (f->bus->app), ITEM_PATH "/Menu",
				   "com.canonical.dbusmenu", "GetLayout",
				   g_variant_new ("(ii^as)", 0, -1, (const char *const[]) { NULL }), &error);
	g_assert_no_error (error);
	g_assert_nonnull (ga_status_item_get_menu (f->item));
}

static void
test_watcher_late (Fixture *f,
		   gconstpointer data)
{
	ga_status_item_set_enabled (f->item, TRUE);
	ga_test_bus_settle (f->bus);
	g_assert_false (ga_status_item_get_registered (f->item));

	watcher_up (f);
	g_assert_true (ga_test_wait (is_registered, f, 10000));
	g_assert_true (ga_status_item_get_watcher_present (f->item));
	g_assert_cmpuint (f->watcher_notifies, ==, 1);
	g_assert_cmpuint (f->registered_notifies, ==, 1);
	assert_item_is_there (f, TRUE);
}

/* As when the shell restarts. */
static void
test_watcher_restarts (Fixture *f,
		       gconstpointer data)
{
	watcher_up (f);
	ga_status_item_set_enabled (f->item, TRUE);
	g_assert_true (ga_test_wait (is_registered, f, 10000));

	watcher_down (f);
	g_assert_true (ga_test_wait (is_not_registered, f, 10000));
	assert_item_is_there (f, FALSE);

	watcher_up (f);
	g_assert_true (ga_test_wait (is_registered, f, 10000));
	ga_test_bus_settle (f->bus);
	g_assert_cmpuint (f->services->len, ==, 2);
	assert_item_is_there (f, TRUE);
}

/* The watcher is seen before the icon is wanted: the setting needs to know. */
static void
test_disable (Fixture *f,
	      gconstpointer data)
{
	watcher_up (f);
	ga_test_bus_settle (f->bus);
	g_assert_true (ga_status_item_get_watcher_present (f->item));
	g_assert_false (ga_status_item_get_registered (f->item));
	g_assert_cmpuint (f->services->len, ==, 0);
	assert_item_is_there (f, FALSE);

	ga_status_item_set_enabled (f->item, TRUE);
	g_assert_true (ga_test_wait (is_registered, f, 10000));

	/* A bar keeps an item that only leaves the bus, and its icon with it.
	 * One that says it is passive, the bar hides. */
	ga_status_item_set_enabled (f->item, FALSE);
	g_assert_false (ga_status_item_get_registered (f->item));
	g_assert_true (ga_status_item_get_watcher_present (f->item));
	ga_test_bus_settle (f->bus);
	assert_status (f, "Passive");
	g_assert_cmpuint (f->statuses->len, ==, 1);
	g_assert_cmpstr (f->statuses->pdata[0], ==, "Passive");

	/* And shows again, with no second registration. */
	ga_status_item_set_enabled (f->item, TRUE);
	g_assert_true (ga_status_item_get_registered (f->item));
	ga_test_bus_settle (f->bus);
	assert_status (f, "Active");
	g_assert_cmpuint (f->statuses->len, ==, 2);
	g_assert_cmpstr (f->statuses->pdata[1], ==, "Active");
	g_assert_cmpuint (f->services->len, ==, 1);
	g_assert_cmpuint (f->registered_notifies, ==, 3);
}

/* Turned off before the watcher answered: the answer does not count. */
static void
test_disable_early (Fixture *f,
		    gconstpointer data)
{
	watcher_up (f);
	ga_test_bus_settle (f->bus);
	ga_status_item_set_enabled (f->item, TRUE);
	ga_status_item_set_enabled (f->item, FALSE);
	ga_test_bus_settle (f->bus);

	g_assert_false (ga_status_item_get_registered (f->item));
	g_assert_cmpuint (f->registered_notifies, ==, 0);
}

/* Off, on and off again while the watcher is slow: neither of its answers,
 * when they come, makes the icon registered. */
static void
test_answer_late (Fixture *f,
		  gconstpointer data)
{
	f->watcher_holds = TRUE;
	watcher_up (f);
	ga_test_bus_settle (f->bus);

	ga_status_item_set_enabled (f->item, TRUE);
	ga_status_item_set_enabled (f->item, FALSE);
	ga_status_item_set_enabled (f->item, TRUE);
	ga_test_bus_settle (f->bus);
	g_assert_cmpuint (f->held->len, ==, 2);
	ga_status_item_set_enabled (f->item, FALSE);

	watcher_answer (f);
	ga_test_bus_settle (f->bus);
	g_assert_false (ga_status_item_get_registered (f->item));
	g_assert_cmpuint (f->registered_notifies, ==, 0);

	/* And the answer that is waited for does. */
	ga_status_item_set_enabled (f->item, TRUE);
	ga_test_bus_settle (f->bus);
	g_assert_false (ga_status_item_get_registered (f->item));
	watcher_answer (f);
	g_assert_true (ga_test_wait (is_registered, f, 10000));
}

static void
test_refused (Fixture *f,
	      gconstpointer data)
{
	f->watcher_refuses = TRUE;
	watcher_up (f);
	ga_status_item_set_enabled (f->item, TRUE);
	ga_test_bus_settle (f->bus);

	g_assert_cmpuint (f->services->len, ==, 1);
	g_assert_true (ga_status_item_get_watcher_present (f->item));
	g_assert_false (ga_status_item_get_registered (f->item));
}

static void
test_activate (Fixture *f,
	       gconstpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) token = NULL;
	g_autoptr(GVariant) activate = NULL;
	g_autoptr(GVariant) secondary = NULL;
	g_autoptr(GVariant) context = NULL;
	g_autoptr(GVariant) scroll = NULL;
	g_autofree char *first = NULL;

	watcher_up (f);
	ga_status_item_set_enabled (f->item, TRUE);
	g_assert_true (ga_test_wait (is_registered, f, 10000));
	g_assert_null (ga_status_item_take_token (f->item));

	token = call (f, ITEM_IFACE, "ProvideXdgActivationToken", g_variant_new ("(s)", "tok"), &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activations, ==, 0);
	activate = call (f, ITEM_IFACE, "Activate", g_variant_new ("(ii)", 0, 0), &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activations, ==, 1);
	first = ga_status_item_take_token (f->item);
	g_assert_cmpstr (first, ==, "tok");
	g_assert_null (ga_status_item_take_token (f->item));

	secondary = call (f, ITEM_IFACE, "SecondaryActivate", g_variant_new ("(ii)", 0, 0), &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activations, ==, 2);

	/* The bar shows the menu itself, and a scroll means nothing here. */
	context = call (f, ITEM_IFACE, "ContextMenu", g_variant_new ("(ii)", 0, 0), &error);
	g_assert_no_error (error);
	scroll = call (f, ITEM_IFACE, "Scroll", g_variant_new ("(is)", 1, "vertical"), &error);
	g_assert_no_error (error);
	g_assert_cmpuint (f->activations, ==, 2);
}

static void
test_dispose (Fixture *f,
	      gconstpointer data)
{
	watcher_up (f);
	ga_status_item_set_enabled (f->item, TRUE);
	g_assert_true (ga_test_wait (is_registered, f, 10000));
	g_clear_object (&f->item);
	ga_test_bus_settle (f->bus);

	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GVariant) reply = call (f, "org.freedesktop.DBus.Properties", "GetAll",
						  g_variant_new ("(s)", ITEM_IFACE), &error);

		g_assert_nonnull (error);
	}

	/* Gone while the watcher has not answered, and while it comes and goes. */
	f->item = ga_status_item_new (f->bus->app, "id", "icon", NULL, "Title");
	ga_status_item_set_enabled (f->item, TRUE);
	g_clear_object (&f->item);
	watcher_down (f);
	watcher_up (f);
	ga_test_bus_settle (f->bus);
}

int
main (int argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_dbus_unset ();

#define ADD(path, function) g_test_add (path, Fixture, NULL, set_up, function, tear_down)
	ADD ("/item/no-watcher", test_no_watcher);
	ADD ("/item/register", test_register);
	ADD ("/item/watcher-late", test_watcher_late);
	ADD ("/item/watcher-restarts", test_watcher_restarts);
	ADD ("/item/disable", test_disable);
	ADD ("/item/disable-early", test_disable_early);
	ADD ("/item/answer-late", test_answer_late);
	ADD ("/item/refused", test_refused);
	ADD ("/item/activate", test_activate);
	ADD ("/item/dispose", test_dispose);
#undef ADD
	return g_test_run ();
}
