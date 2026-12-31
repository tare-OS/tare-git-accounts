/* SPDX-License-Identifier: MIT */

#include "ga-dbus-menu.h"

#define MENU_IFACE "com.canonical.dbusmenu"

static const char menu_xml[] =
	"<node><interface name='" MENU_IFACE "'>"
	"<property name='Version' type='u' access='read'/>"
	"<property name='TextDirection' type='s' access='read'/>"
	"<property name='Status' type='s' access='read'/>"
	"<property name='IconThemePath' type='as' access='read'/>"
	"<method name='GetLayout'>"
	"<arg type='i' name='parentId' direction='in'/>"
	"<arg type='i' name='recursionDepth' direction='in'/>"
	"<arg type='as' name='propertyNames' direction='in'/>"
	"<arg type='u' name='revision' direction='out'/>"
	"<arg type='(ia{sv}av)' name='layout' direction='out'/>"
	"</method>"
	"<method name='GetGroupProperties'>"
	"<arg type='ai' name='ids' direction='in'/>"
	"<arg type='as' name='propertyNames' direction='in'/>"
	"<arg type='a(ia{sv})' name='properties' direction='out'/>"
	"</method>"
	"<method name='GetProperty'>"
	"<arg type='i' name='id' direction='in'/>"
	"<arg type='s' name='name' direction='in'/>"
	"<arg type='v' name='value' direction='out'/>"
	"</method>"
	"<method name='Event'>"
	"<arg type='i' name='id' direction='in'/>"
	"<arg type='s' name='eventId' direction='in'/>"
	"<arg type='v' name='data' direction='in'/>"
	"<arg type='u' name='timestamp' direction='in'/>"
	"</method>"
	"<method name='EventGroup'>"
	"<arg type='a(isvu)' name='events' direction='in'/>"
	"<arg type='ai' name='idErrors' direction='out'/>"
	"</method>"
	"<method name='AboutToShow'>"
	"<arg type='i' name='id' direction='in'/>"
	"<arg type='b' name='needUpdate' direction='out'/>"
	"</method>"
	"<method name='AboutToShowGroup'>"
	"<arg type='ai' name='ids' direction='in'/>"
	"<arg type='ai' name='updatesNeeded' direction='out'/>"
	"<arg type='ai' name='idErrors' direction='out'/>"
	"</method>"
	"<signal name='ItemsPropertiesUpdated'>"
	"<arg type='a(ia{sv})' name='updatedProps'/>"
	"<arg type='a(ias)' name='removedProps'/>"
	"</signal>"
	"<signal name='LayoutUpdated'>"
	"<arg type='u' name='revision'/>"
	"<arg type='i' name='parent'/>"
	"</signal>"
	"<signal name='ItemActivationRequested'>"
	"<arg type='i' name='id'/>"
	"<arg type='u' name='timestamp'/>"
	"</signal>"
	"</interface></node>";

typedef struct {
	char	   *action;	/* NULL: a separator */
	char	   *label;
	gboolean    enabled;
	GaMenuMark  mark;
} Entry;

struct _GaDbusMenu {
	GObject		 parent_instance;

	GDBusConnection *connection;	/* NULL when not on the bus */
	char		*path;
	guint		 registration;

	GArray		*entries;	/* of Entry */
	/* The id of the first entry; the root is 0. An id is never given to a
	 * second entry: the bar can send a click for the menu it was showing
	 * after the entries changed, and that click is to find nothing. */
	gint32		 first_id;
	guint32		 revision;
};

G_DEFINE_FINAL_TYPE (GaDbusMenu, ga_dbus_menu, G_TYPE_OBJECT)

enum {
	ACTIVATED,
	N_SIGNALS,
};

static guint signals[N_SIGNALS];

static void
entry_clear (gpointer data)
{
	Entry *entry = data;

	g_free (entry->action);
	g_free (entry->label);
}

/* NULL for the root and for an id that no entry has. */
static const Entry *
find_entry (GaDbusMenu *self,
	    gint32 id)
{
	if (id < self->first_id || (guint) (id - self->first_id) >= self->entries->len)
		return NULL;
	return &g_array_index (self->entries, Entry, id - self->first_id);
}

static gboolean
has_id (GaDbusMenu *self,
	gint32 id)
{
	return id == 0 || find_entry (self, id) != NULL;
}

/* In a label "_" comes before the letter to press, and "__" is the "_" itself. */
static char *
escape_label (const char *label)
{
	GString *escaped = g_string_new (NULL);

	for (const char *p = label != NULL ? label : ""; *p != '\0'; p++) {
		if (*p == '_')
			g_string_append_c (escaped, '_');
		g_string_append_c (escaped, *p);
	}
	return g_string_free (escaped, FALSE);
}

/* Takes the value, which is added only when it was asked for: no names asks
 * for every property. */
static void
add_property (GVariantBuilder *builder,
	      const char *const *names,
	      const char *name,
	      GVariant *value)
{
	if (names == NULL || names[0] == NULL || g_strv_contains (names, name))
		g_variant_builder_add (builder, "{sv}", name, value);
	else
		g_variant_unref (g_variant_ref_sink (value));
}

/* The a{sv} of the root or of an entry. The id is one that the menu has. */
static GVariant *
properties_of (GaDbusMenu *self,
	       gint32 id,
	       const char *const *names)
{
	const Entry *entry = find_entry (self, id);
	GVariantBuilder builder;

	g_variant_builder_init (&builder, G_VARIANT_TYPE ("a{sv}"));
	if (entry == NULL) {
		add_property (&builder, names, "children-display", g_variant_new_string ("submenu"));
	} else if (entry->action == NULL) {
		add_property (&builder, names, "type", g_variant_new_string ("separator"));
		add_property (&builder, names, "visible", g_variant_new_boolean (TRUE));
	} else {
		add_property (&builder, names, "label", g_variant_new_take_string (escape_label (entry->label)));
		add_property (&builder, names, "enabled", g_variant_new_boolean (entry->enabled));
		add_property (&builder, names, "visible", g_variant_new_boolean (TRUE));
		if (entry->mark != GA_MENU_MARK_NONE) {
			add_property (&builder, names, "toggle-type", g_variant_new_string ("radio"));
			add_property (&builder, names, "toggle-state",
				      g_variant_new_int32 (entry->mark == GA_MENU_MARK_ON ? 1 : 0));
		}
	}
	return g_variant_builder_end (&builder);
}

/* The (ia{sv}av) of the root or of an entry. Only the root has children. */
static GVariant *
layout_of (GaDbusMenu *self,
	   gint32 id,
	   gint32 depth,
	   const char *const *names)
{
	GVariantBuilder children;

	g_variant_builder_init (&children, G_VARIANT_TYPE ("av"));
	if (id == 0 && depth != 0) {
		for (guint i = 0; i < self->entries->len; i++)
			g_variant_builder_add (&children, "v",
					       layout_of (self, self->first_id + (gint32) i, depth - 1, names));
	}
	return g_variant_new ("(i@a{sv}av)", id, properties_of (self, id, names), &children);
}

static void
return_no_such_id (GDBusMethodInvocation *invocation,
		   gint32 id)
{
	g_dbus_method_invocation_return_error (invocation, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
					       "The menu has no entry %d.", id);
}

/* The action that an event chooses, or NULL: an entry is chosen by a click,
 * when it is not a separator and can be chosen. */
static char *
action_of_event (GaDbusMenu *self,
		 gint32 id,
		 const char *event)
{
	const Entry *entry = find_entry (self, id);

	if (entry == NULL || entry->action == NULL || !entry->enabled || !g_str_equal (event, "clicked"))
		return NULL;
	return g_strdup (entry->action);
}

static void
handle_get_layout (GaDbusMenu *self,
		   GVariant *parameters,
		   GDBusMethodInvocation *invocation)
{
	gint32 parent, depth;
	g_autofree const char **names = NULL;

	g_variant_get (parameters, "(ii^a&s)", &parent, &depth, &names);
	if (!has_id (self, parent)) {
		return_no_such_id (invocation, parent);
		return;
	}
	g_dbus_method_invocation_return_value (invocation,
					       g_variant_new ("(u@(ia{sv}av))", self->revision,
							      layout_of (self, parent, depth, names)));
}

static void
handle_get_group_properties (GaDbusMenu *self,
			     GVariant *parameters,
			     GDBusMethodInvocation *invocation)
{
	g_autoptr(GVariant) ids = NULL;
	g_autofree const char **names = NULL;
	GVariantBuilder builder;
	gsize n_ids;

	g_variant_get (parameters, "(@ai^a&s)", &ids, &names);
	n_ids = g_variant_n_children (ids);
	g_variant_builder_init (&builder, G_VARIANT_TYPE ("a(ia{sv})"));
	if (n_ids == 0) {
		/* No ids asks for every one. */
		g_variant_builder_add (&builder, "(i@a{sv})", 0, properties_of (self, 0, names));
		for (guint i = 0; i < self->entries->len; i++) {
			gint32 id = self->first_id + (gint32) i;

			g_variant_builder_add (&builder, "(i@a{sv})", id, properties_of (self, id, names));
		}
	}
	for (gsize i = 0; i < n_ids; i++) {
		gint32 id;

		g_variant_get_child (ids, i, "i", &id);
		if (has_id (self, id))
			g_variant_builder_add (&builder, "(i@a{sv})", id, properties_of (self, id, names));
	}
	g_dbus_method_invocation_return_value (invocation, g_variant_new ("(a(ia{sv}))", &builder));
}

static void
handle_get_property (GaDbusMenu *self,
		     GVariant *parameters,
		     GDBusMethodInvocation *invocation)
{
	gint32 id;
	const char *name;
	g_autoptr(GVariant) properties = NULL;
	g_autoptr(GVariant) value = NULL;

	g_variant_get (parameters, "(i&s)", &id, &name);
	if (!has_id (self, id)) {
		return_no_such_id (invocation, id);
		return;
	}
	properties = g_variant_ref_sink (properties_of (self, id, NULL));
	value = g_variant_lookup_value (properties, name, NULL);
	if (value == NULL) {
		g_dbus_method_invocation_return_error (invocation, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
						       "Entry %d has no property “%s”.", id, name);
		return;
	}
	g_dbus_method_invocation_return_value (invocation, g_variant_new ("(v)", value));
}

static void
handle_event (GaDbusMenu *self,
	      GVariant *parameters,
	      GDBusMethodInvocation *invocation)
{
	gint32 id;
	const char *event;
	g_autofree char *action = NULL;

	g_variant_get (parameters, "(i&sv@u)", &id, &event, NULL, NULL);
	if (!has_id (self, id)) {
		return_no_such_id (invocation, id);
		return;
	}
	action = action_of_event (self, id, event);
	/* The answer first: what the action does can end the app. */
	g_dbus_method_invocation_return_value (invocation, NULL);
	if (action != NULL)
		g_signal_emit (self, signals[ACTIVATED], 0, action);
}

static void
handle_event_group (GaDbusMenu *self,
		    GVariant *parameters,
		    GDBusMethodInvocation *invocation)
{
	g_autoptr(GVariant) events = g_variant_get_child_value (parameters, 0);
	g_autoptr(GPtrArray) actions = g_ptr_array_new_with_free_func (g_free);
	GVariantBuilder failed;
	GVariantIter iter;
	gint32 id;
	const char *event;

	g_variant_builder_init (&failed, G_VARIANT_TYPE ("ai"));
	g_variant_iter_init (&iter, events);
	while (g_variant_iter_next (&iter, "(i&sv@u)", &id, &event, NULL, NULL)) {
		char *action;

		if (!has_id (self, id)) {
			g_variant_builder_add (&failed, "i", id);
			continue;
		}
		action = action_of_event (self, id, event);
		if (action != NULL)
			g_ptr_array_add (actions, action);
	}
	g_dbus_method_invocation_return_value (invocation, g_variant_new ("(ai)", &failed));

	/* An action can change the entries, or let go of the menu. */
	g_object_ref (self);
	for (guint i = 0; i < actions->len; i++)
		g_signal_emit (self, signals[ACTIVATED], 0, actions->pdata[i]);
	g_object_unref (self);
}

static void
handle_about_to_show (GaDbusMenu *self,
		      GVariant *parameters,
		      GDBusMethodInvocation *invocation)
{
	gint32 id;

	g_variant_get (parameters, "(i)", &id);
	if (!has_id (self, id)) {
		return_no_such_id (invocation, id);
		return;
	}
	/* The entries the bar has are the ones there are. */
	g_dbus_method_invocation_return_value (invocation, g_variant_new ("(b)", FALSE));
}

static void
handle_about_to_show_group (GaDbusMenu *self,
			    GVariant *parameters,
			    GDBusMethodInvocation *invocation)
{
	g_autoptr(GVariant) ids = g_variant_get_child_value (parameters, 0);
	GVariantBuilder updates, failed;
	GVariantIter iter;
	gint32 id;

	g_variant_builder_init (&updates, G_VARIANT_TYPE ("ai"));
	g_variant_builder_init (&failed, G_VARIANT_TYPE ("ai"));
	g_variant_iter_init (&iter, ids);
	while (g_variant_iter_next (&iter, "i", &id)) {
		if (!has_id (self, id))
			g_variant_builder_add (&failed, "i", id);
	}
	g_dbus_method_invocation_return_value (invocation, g_variant_new ("(aiai)", &updates, &failed));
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
	GaDbusMenu *self = data;

	if (g_str_equal (method, "GetLayout"))
		handle_get_layout (self, parameters, invocation);
	else if (g_str_equal (method, "GetGroupProperties"))
		handle_get_group_properties (self, parameters, invocation);
	else if (g_str_equal (method, "GetProperty"))
		handle_get_property (self, parameters, invocation);
	else if (g_str_equal (method, "Event"))
		handle_event (self, parameters, invocation);
	else if (g_str_equal (method, "EventGroup"))
		handle_event_group (self, parameters, invocation);
	else if (g_str_equal (method, "AboutToShow"))
		handle_about_to_show (self, parameters, invocation);
	else if (g_str_equal (method, "AboutToShowGroup"))
		handle_about_to_show_group (self, parameters, invocation);
	else
		g_dbus_method_invocation_return_error (invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
						       "No method “%s”.", method);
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
	if (g_str_equal (name, "Version"))
		return g_variant_new_uint32 (3);
	if (g_str_equal (name, "TextDirection"))
		return g_variant_new_string ("ltr");
	if (g_str_equal (name, "Status"))
		return g_variant_new_string ("normal");
	if (g_str_equal (name, "IconThemePath"))
		return g_variant_new_strv (NULL, 0);
	g_set_error (error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY, "No property “%s”.", name);
	return NULL;
}

static const GDBusInterfaceVTable vtable = {
	.method_call = method_call,
	.get_property = get_property,
};

/* Parsed once and kept: the bus keeps pointers into it. */
static GDBusInterfaceInfo *
menu_interface (void)
{
	static GDBusNodeInfo *node;

	if (g_once_init_enter_pointer (&node)) {
		g_autoptr(GError) error = NULL;
		GDBusNodeInfo *parsed = g_dbus_node_info_new_for_xml (menu_xml, &error);

		g_assert_no_error (error);
		g_once_init_leave_pointer (&node, parsed);
	}
	return node->interfaces[0];
}

static void
ga_dbus_menu_dispose (GObject *object)
{
	ga_dbus_menu_unexport (GA_DBUS_MENU (object));
	G_OBJECT_CLASS (ga_dbus_menu_parent_class)->dispose (object);
}

static void
ga_dbus_menu_finalize (GObject *object)
{
	GaDbusMenu *self = GA_DBUS_MENU (object);

	g_array_unref (self->entries);
	G_OBJECT_CLASS (ga_dbus_menu_parent_class)->finalize (object);
}

static void
ga_dbus_menu_class_init (GaDbusMenuClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = ga_dbus_menu_dispose;
	object_class->finalize = ga_dbus_menu_finalize;

	signals[ACTIVATED] = g_signal_new ("activated", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0,
					   NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
ga_dbus_menu_init (GaDbusMenu *self)
{
	self->entries = g_array_new (FALSE, TRUE, sizeof (Entry));
	g_array_set_clear_func (self->entries, entry_clear);
	self->first_id = 1;
	self->revision = 1;
}

GaDbusMenu *
ga_dbus_menu_new (void)
{
	return g_object_new (GA_TYPE_DBUS_MENU, NULL);
}

gboolean
ga_dbus_menu_export (GaDbusMenu *self,
		     GDBusConnection *connection,
		     const char *path,
		     GError **error)
{
	guint registration;

	g_return_val_if_fail (GA_IS_DBUS_MENU (self), FALSE);
	g_return_val_if_fail (G_IS_DBUS_CONNECTION (connection), FALSE);
	g_return_val_if_fail (self->connection == NULL, FALSE);

	registration = g_dbus_connection_register_object (connection, path, menu_interface (), &vtable,
							  self, NULL, error);
	if (registration == 0)
		return FALSE;
	self->registration = registration;
	self->connection = g_object_ref (connection);
	self->path = g_strdup (path);
	return TRUE;
}

void
ga_dbus_menu_unexport (GaDbusMenu *self)
{
	g_return_if_fail (GA_IS_DBUS_MENU (self));

	if (self->connection == NULL)
		return;
	g_dbus_connection_unregister_object (self->connection, self->registration);
	self->registration = 0;
	g_clear_object (&self->connection);
	g_clear_pointer (&self->path, g_free);
}

static gboolean
same_entries (GaDbusMenu *self,
	      const GaMenuEntry *entries,
	      gsize n_entries)
{
	if (self->entries->len != n_entries)
		return FALSE;
	for (gsize i = 0; i < n_entries; i++) {
		const Entry *have = &g_array_index (self->entries, Entry, i);

		if (g_strcmp0 (have->action, entries[i].action) != 0 ||
		    g_strcmp0 (have->label, entries[i].label) != 0 ||
		    !have->enabled != !entries[i].enabled || have->mark != entries[i].mark)
			return FALSE;
	}
	return TRUE;
}

void
ga_dbus_menu_set_entries (GaDbusMenu *self,
			  const GaMenuEntry *entries,
			  gsize n_entries)
{
	g_return_if_fail (GA_IS_DBUS_MENU (self));
	g_return_if_fail (entries != NULL || n_entries == 0);

	if (same_entries (self, entries, n_entries))
		return;

	self->first_id += (gint32) self->entries->len;
	g_array_set_size (self->entries, 0);
	for (gsize i = 0; i < n_entries; i++) {
		Entry entry = {
			.action = g_strdup (entries[i].action),
			.label = g_strdup (entries[i].label),
			.enabled = entries[i].enabled,
			.mark = entries[i].mark,
		};

		g_array_append_val (self->entries, entry);
	}
	self->revision++;

	if (self->connection != NULL)
		g_dbus_connection_emit_signal (self->connection, NULL, self->path, MENU_IFACE, "LayoutUpdated",
					       g_variant_new ("(ui)", self->revision, 0), NULL);
}
