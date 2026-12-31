/* SPDX-License-Identifier: MIT */

#include "ga-status-item.h"

#define WATCHER_NAME "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"
#define ITEM_IFACE "org.kde.StatusNotifierItem"
#define ITEM_PATH "/StatusNotifierItem"
#define MENU_PATH ITEM_PATH "/Menu"

static const char item_xml[] =
	"<node><interface name='" ITEM_IFACE "'>"
	"<property name='Category' type='s' access='read'/>"
	"<property name='Id' type='s' access='read'/>"
	"<property name='Title' type='s' access='read'/>"
	"<property name='Status' type='s' access='read'/>"
	"<property name='WindowId' type='i' access='read'/>"
	"<property name='IconName' type='s' access='read'/>"
	"<property name='IconThemePath' type='s' access='read'/>"
	"<property name='OverlayIconName' type='s' access='read'/>"
	"<property name='AttentionIconName' type='s' access='read'/>"
	"<property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
	"<property name='ItemIsMenu' type='b' access='read'/>"
	"<property name='Menu' type='o' access='read'/>"
	"<method name='Activate'>"
	"<arg type='i' name='x' direction='in'/><arg type='i' name='y' direction='in'/>"
	"</method>"
	"<method name='SecondaryActivate'>"
	"<arg type='i' name='x' direction='in'/><arg type='i' name='y' direction='in'/>"
	"</method>"
	"<method name='ContextMenu'>"
	"<arg type='i' name='x' direction='in'/><arg type='i' name='y' direction='in'/>"
	"</method>"
	"<method name='Scroll'>"
	"<arg type='i' name='delta' direction='in'/><arg type='s' name='orientation' direction='in'/>"
	"</method>"
	"<method name='ProvideXdgActivationToken'>"
	"<arg type='s' name='token' direction='in'/>"
	"</method>"
	"<signal name='NewTitle'/>"
	"<signal name='NewIcon'/>"
	"<signal name='NewAttentionIcon'/>"
	"<signal name='NewOverlayIcon'/>"
	"<signal name='NewToolTip'/>"
	"<signal name='NewStatus'><arg type='s' name='status'/></signal>"
	"</interface></node>";

struct _GaStatusItem {
	GObject		 parent_instance;

	GDBusConnection *connection;
	char		*id;
	char		*icon_name;
	char		*icon_theme_path;
	char		*title;
	GaDbusMenu	*menu;

	guint		 watch;
	guint		 registration;	/* of the object on the bus; 0 when it is not there */
	GCancellable	*registering;	/* the call to the watcher that has no answer yet */
	gboolean	 taken;		/* the watcher has the item */
	gboolean	 shown;		/* what the item says of itself: active, or passive */
	gboolean	 enabled;
	gboolean	 watcher_present;
	gboolean	 registered;
	char		*token;
};

G_DEFINE_FINAL_TYPE (GaStatusItem, ga_status_item, G_TYPE_OBJECT)

enum {
	PROP_0,
	PROP_WATCHER_PRESENT,
	PROP_REGISTERED,
	N_PROPS,
};

enum {
	ACTIVATE,
	N_SIGNALS,
};

static GParamSpec *properties[N_PROPS];
static guint signals[N_SIGNALS];

/* What a callback that can come after the item is gone is given: the item is
 * looked for, not kept. */
static GWeakRef *
weak_new (GaStatusItem *self)
{
	GWeakRef *weak = g_new (GWeakRef, 1);

	g_weak_ref_init (weak, self);
	return weak;
}

static void
weak_free (gpointer data)
{
	GWeakRef *weak = data;

	g_weak_ref_clear (weak);
	g_free (weak);
}

static void
set_registered (GaStatusItem *self,
		gboolean registered)
{
	if (self->registered == registered)
		return;
	self->registered = registered;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_REGISTERED]);
}

static void
method_call (GDBusConnection *connection,
	     const char *sender,
	     const char *path,
	     const char *interface,
	     const char *method,
	     GVariant *parameters,
	     GDBusMethodInvocation *invocation,
	     gpointer data)
{
	GaStatusItem *self = data;

	if (g_str_equal (method, "ProvideXdgActivationToken")) {
		g_free (self->token);
		g_variant_get (parameters, "(s)", &self->token);
		g_dbus_method_invocation_return_value (invocation, NULL);
	} else if (g_str_equal (method, "Activate") || g_str_equal (method, "SecondaryActivate")) {
		/* The answer first: what follows can end the app. */
		g_dbus_method_invocation_return_value (invocation, NULL);
		g_signal_emit (self, signals[ACTIVATE], 0);
	} else if (g_str_equal (method, "ContextMenu") || g_str_equal (method, "Scroll")) {
		/* The bar draws the menu itself, from the Menu property. */
		g_dbus_method_invocation_return_value (invocation, NULL);
	} else {
		g_dbus_method_invocation_return_error (invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
						       "No method “%s”.", method);
	}
}

static GVariant *
get_property (GDBusConnection *connection,
	      const char *sender,
	      const char *path,
	      const char *interface,
	      const char *name,
	      GError **error,
	      gpointer data)
{
	GaStatusItem *self = data;

	if (g_str_equal (name, "Category"))
		return g_variant_new_string ("ApplicationStatus");
	if (g_str_equal (name, "Id"))
		return g_variant_new_string (self->id);
	if (g_str_equal (name, "Title"))
		return g_variant_new_string (self->title);
	if (g_str_equal (name, "Status"))
		return g_variant_new_string (self->shown ? "Active" : "Passive");
	if (g_str_equal (name, "WindowId"))
		return g_variant_new_int32 (0);
	if (g_str_equal (name, "IconName"))
		return g_variant_new_string (self->icon_name);
	if (g_str_equal (name, "IconThemePath"))
		return g_variant_new_string (self->icon_theme_path);
	if (g_str_equal (name, "OverlayIconName") || g_str_equal (name, "AttentionIconName"))
		return g_variant_new_string ("");
	if (g_str_equal (name, "ToolTip"))
		return g_variant_new ("(sa(iiay)ss)", "", NULL, self->title, "");
	if (g_str_equal (name, "ItemIsMenu"))
		return g_variant_new_boolean (FALSE);
	if (g_str_equal (name, "Menu"))
		return g_variant_new_object_path (MENU_PATH);
	g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "No property “%s”.", name);
	return NULL;
}

static const GDBusInterfaceVTable vtable = {
	.method_call = method_call,
	.get_property = get_property,
};

/* Parsed once and kept: the bus keeps pointers into it. */
static GDBusInterfaceInfo *
item_interface (void)
{
	static GDBusNodeInfo *node;

	if (g_once_init_enter_pointer (&node)) {
		g_autoptr(GError) error = NULL;
		GDBusNodeInfo *parsed = g_dbus_node_info_new_for_xml (item_xml, &error);

		g_assert_no_error (error);
		g_once_init_leave_pointer (&node, parsed);
	}
	return node->interfaces[0];
}

static void
register_cb (GObject *source,
	     GAsyncResult *result,
	     gpointer data)
{
	g_autoptr(GaStatusItem) self = g_weak_ref_get (data);
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), result, &error);

	weak_free (data);
	/* Cancelled: the icon is no longer wanted, or this watcher has left. */
	if (self == NULL || g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	g_clear_object (&self->registering);
	if (reply == NULL) {
		g_debug ("The watcher did not take the icon: %s", error->message);
		return;
	}
	self->taken = TRUE;
	set_registered (self, TRUE);
}

static void
put_on_bus (GaStatusItem *self)
{
	g_autoptr(GError) error = NULL;

	self->registration = g_dbus_connection_register_object (self->connection, ITEM_PATH, item_interface (),
								&vtable, self, NULL, &error);
	if (self->registration == 0) {
		g_warning ("The top-bar icon cannot be put on the bus: %s", error->message);
		return;
	}
	if (!ga_dbus_menu_export (self->menu, self->connection, MENU_PATH, &error)) {
		g_warning ("The top-bar icon's menu cannot be put on the bus: %s", error->message);
		g_dbus_connection_unregister_object (self->connection, self->registration);
		self->registration = 0;
		return;
	}

	/* By its path: the watcher takes the name from who called. */
	self->shown = TRUE;
	self->registering = g_cancellable_new ();
	g_dbus_connection_call (self->connection, WATCHER_NAME, WATCHER_PATH, WATCHER_NAME,
				"RegisterStatusNotifierItem", g_variant_new ("(s)", ITEM_PATH), NULL,
				G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, self->registering, register_cb,
				weak_new (self));
}

static void
take_off_bus (GaStatusItem *self)
{
	if (self->registering != NULL) {
		g_cancellable_cancel (self->registering);
		g_clear_object (&self->registering);
	}
	self->taken = FALSE;
	if (self->registration != 0) {
		g_dbus_connection_unregister_object (self->connection, self->registration);
		self->registration = 0;
		ga_dbus_menu_unexport (self->menu);
	}
}

/* A bar hides an item that says it is passive. */
static void
set_shown (GaStatusItem *self,
	   gboolean shown)
{
	if (self->shown == shown)
		return;
	self->shown = shown;
	g_dbus_connection_emit_signal (self->connection, NULL, ITEM_PATH, ITEM_IFACE, "NewStatus",
				       g_variant_new ("(s)", shown ? "Active" : "Passive"), NULL);
}

/* The item goes on the bus when it is wanted and a watcher is there. Once
 * the watcher has taken it, it stays for as long as that watcher does: a bar
 * keeps the icon of an item that only leaves the bus, so an item that is no
 * longer wanted says that it is passive instead, and the bar hides it. */
static void
sync_bus (GaStatusItem *self)
{
	if (!self->watcher_present || (!self->enabled && !self->taken)) {
		take_off_bus (self);
	} else if (self->registration == 0) {
		put_on_bus (self);
	} else if (self->taken) {
		set_shown (self, self->enabled);
	}
	set_registered (self, self->taken && self->enabled);
}

static void
set_watcher_present (GaStatusItem *self,
		     gboolean present)
{
	if (self->watcher_present != present) {
		self->watcher_present = present;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_WATCHER_PRESENT]);
	}
	sync_bus (self);
}

static void
watcher_appeared (GDBusConnection *connection,
		  const char *name,
		  const char *owner,
		  gpointer data)
{
	g_autoptr(GaStatusItem) self = g_weak_ref_get (data);

	if (self != NULL)
		set_watcher_present (self, TRUE);
}

/* Also when another takes the watcher's name: the new one is then said to
 * have appeared, and the item registers with it. */
static void
watcher_vanished (GDBusConnection *connection,
		  const char *name,
		  gpointer data)
{
	g_autoptr(GaStatusItem) self = g_weak_ref_get (data);

	if (self != NULL)
		set_watcher_present (self, FALSE);
}

static void
ga_status_item_get_property (GObject *object,
			     guint prop_id,
			     GValue *value,
			     GParamSpec *pspec)
{
	GaStatusItem *self = GA_STATUS_ITEM (object);

	switch (prop_id) {
	case PROP_WATCHER_PRESENT:
		g_value_set_boolean (value, self->watcher_present);
		break;
	case PROP_REGISTERED:
		g_value_set_boolean (value, self->registered);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
ga_status_item_dispose (GObject *object)
{
	GaStatusItem *self = GA_STATUS_ITEM (object);

	if (self->watch != 0) {
		g_bus_unwatch_name (self->watch);
		self->watch = 0;
	}
	if (self->connection != NULL)
		take_off_bus (self);
	g_clear_object (&self->menu);
	g_clear_object (&self->connection);
	G_OBJECT_CLASS (ga_status_item_parent_class)->dispose (object);
}

static void
ga_status_item_finalize (GObject *object)
{
	GaStatusItem *self = GA_STATUS_ITEM (object);

	g_free (self->id);
	g_free (self->icon_name);
	g_free (self->icon_theme_path);
	g_free (self->title);
	g_free (self->token);
	G_OBJECT_CLASS (ga_status_item_parent_class)->finalize (object);
}

static void
ga_status_item_class_init (GaStatusItemClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = ga_status_item_get_property;
	object_class->dispose = ga_status_item_dispose;
	object_class->finalize = ga_status_item_finalize;

	properties[PROP_WATCHER_PRESENT] =
		g_param_spec_boolean ("watcher-present", NULL, NULL, FALSE,
				      G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	properties[PROP_REGISTERED] =
		g_param_spec_boolean ("registered", NULL, NULL, FALSE,
				      G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	signals[ACTIVATE] = g_signal_new ("activate", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0,
					  NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
ga_status_item_init (GaStatusItem *self)
{
	self->menu = ga_dbus_menu_new ();
}

GaStatusItem *
ga_status_item_new (GDBusConnection *connection,
		    const char *id,
		    const char *icon_name,
		    const char *icon_theme_path,
		    const char *title)
{
	GaStatusItem *self;

	g_return_val_if_fail (G_IS_DBUS_CONNECTION (connection), NULL);
	g_return_val_if_fail (id != NULL && icon_name != NULL && title != NULL, NULL);

	self = g_object_new (GA_TYPE_STATUS_ITEM, NULL);
	self->connection = g_object_ref (connection);
	self->id = g_strdup (id);
	self->icon_name = g_strdup (icon_name);
	self->icon_theme_path = g_strdup (icon_theme_path != NULL ? icon_theme_path : "");
	self->title = g_strdup (title);
	self->watch = g_bus_watch_name_on_connection (connection, WATCHER_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
						      watcher_appeared, watcher_vanished, weak_new (self),
						      weak_free);
	return self;
}

GaDbusMenu *
ga_status_item_get_menu (GaStatusItem *self)
{
	g_return_val_if_fail (GA_IS_STATUS_ITEM (self), NULL);

	return self->menu;
}

void
ga_status_item_set_enabled (GaStatusItem *self,
			    gboolean enabled)
{
	g_return_if_fail (GA_IS_STATUS_ITEM (self));

	self->enabled = !!enabled;
	sync_bus (self);
}

gboolean
ga_status_item_get_watcher_present (GaStatusItem *self)
{
	g_return_val_if_fail (GA_IS_STATUS_ITEM (self), FALSE);

	return self->watcher_present;
}

gboolean
ga_status_item_get_registered (GaStatusItem *self)
{
	g_return_val_if_fail (GA_IS_STATUS_ITEM (self), FALSE);

	return self->registered;
}

char *
ga_status_item_take_token (GaStatusItem *self)
{
	g_return_val_if_fail (GA_IS_STATUS_ITEM (self), NULL);

	return g_steal_pointer (&self->token);
}
