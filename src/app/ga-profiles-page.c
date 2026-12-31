/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-profiles-page.h"

#include <glib/gi18n.h>

#include "ga-avatars.h"

struct _GaProfilesPage {
	AdwBin parent_instance;

	GaSession	*session;
	GtkStack	*stack;
	AdwStatusPage	*tool_page;

	/* The account that is signed in. */
	AdwAvatar	*avatar;
	GtkLabel	*name_label;
	GtkLabel	*detail_label;
	GtkLabel	*pill;
	GtkWidget	*buttons;
	GtkWidget	*sign_in_button;
	GtkWidget	*again_button;
	GtkWidget	*use_button;
	GtkWidget	*sign_out_button;

	GtkWidget	*notice;	/* git is not set up to use gh */

	AdwBin		*list_bin;
	char		*listed;	/* what the list shows, to make it again only when that changed */
};

G_DEFINE_FINAL_TYPE (GaProfilesPage, ga_profiles_page, ADW_TYPE_BIN)

static GtkWidget *
label_new (const char *text,
	   const char *css_class)
{
	GtkWidget *label = gtk_label_new (text);

	gtk_label_set_xalign (GTK_LABEL (label), 0);
	gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
	if (css_class != NULL)
		gtk_widget_add_css_class (label, css_class);
	return label;
}

static GtkWidget *
pill_new (void)
{
	GtkWidget *pill = gtk_label_new (NULL);

	gtk_widget_add_css_class (pill, "ga-pill");
	gtk_widget_set_valign (pill, GTK_ALIGN_CENTER);
	gtk_widget_set_halign (pill, GTK_ALIGN_START);
	return pill;
}

/* The kind is "success", "warning" or "neutral". */
static void
set_pill (GtkLabel *pill,
	  const char *text,
	  const char *kind)
{
	static const char *const kinds[] = { "success", "warning", "neutral" };

	gtk_label_set_label (pill, text);
	for (gsize i = 0; i < G_N_ELEMENTS (kinds); i++)
		gtk_widget_remove_css_class (GTK_WIDGET (pill), kinds[i]);
	gtk_widget_add_css_class (GTK_WIDGET (pill), kind);
}

static GtkWidget *
action_button (const char *label,
	       const char *action,
	       const char *css_class)
{
	GtkWidget *button = gtk_button_new_with_mnemonic (label);

	gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action);
	gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
	if (css_class != NULL)
		gtk_widget_add_css_class (button, css_class);
	return button;
}

/* The profile of the account that gh has signed in, or NULL. */
static const GaProfile *
account_profile (GaProfilesPage *self)
{
	const GaAccount *account = ga_session_get_account (self->session);

	if (account == NULL)
		return NULL;
	return ga_profile_store_find_login (ga_session_get_store (self->session), account->login);
}

static void
update_account (GaProfilesPage *self)
{
	const GaAccount *account = ga_session_get_account (self->session);
	const GaIdentity *identity = ga_session_get_identity (self->session);
	gboolean set_up = account_profile (self) != NULL;
	gboolean expired = account != NULL && set_up && !account->valid;

	ga_avatars_show (self->avatar, account != NULL ? account->login : NULL);
	/* The ring is for the account whose commits these are, and for no other. */
	if (account != NULL && set_up && !expired)
		gtk_widget_add_css_class (GTK_WIDGET (self->avatar), "ga-current");
	else
		gtk_widget_remove_css_class (GTK_WIDGET (self->avatar), "ga-current");
	if (account == NULL) {
		gtk_label_set_label (self->name_label, _("No account is signed in"));
		gtk_label_set_label (self->detail_label,
				     _("Git and the GitHub CLI on this computer will use your account."));
	} else if (!set_up) {
		gtk_label_set_label (self->name_label, account->login);
		gtk_label_set_label (self->detail_label, _("Signed in to GitHub CLI, and not set up here yet."));
		set_pill (self->pill, _("Not set up"), "neutral");
	} else {
		gtk_label_set_label (self->name_label, identity->name != NULL ? identity->name : account->login);
		gtk_label_set_label (self->detail_label, account->login);
		if (expired)
			set_pill (self->pill, _("Sign-in expired"), "warning");
		else
			set_pill (self->pill, _("Active"), "success");
	}
	gtk_widget_set_visible (GTK_WIDGET (self->pill), account != NULL);
	gtk_widget_set_visible (self->sign_in_button, account == NULL);
	gtk_widget_set_visible (self->use_button, account != NULL && !set_up);
	gtk_widget_set_visible (self->sign_out_button, account != NULL && !set_up);
	gtk_widget_set_visible (self->again_button, expired);
	gtk_widget_set_visible (self->buttons, account == NULL || !set_up || expired);

	gtk_widget_set_visible (self->notice, account != NULL && set_up &&
						      !ga_session_get_git_uses_gh (self->session));
}

static void
attach (GtkGrid *grid,
	GtkWidget *child,
	int column,
	int row,
	gboolean first,
	gboolean last)
{
	gtk_widget_set_margin_top (child, 10);
	gtk_widget_set_margin_bottom (child, 10);
	gtk_widget_set_margin_start (child, first ? 16 : 0);
	gtk_widget_set_margin_end (child, last ? 8 : 0);
	gtk_grid_attach (grid, child, column, row, 1, 1);
}

static GtkWidget *
two_lines (const char *first,
	   const char *second)
{
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);

	gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
	gtk_widget_set_hexpand (box, TRUE);
	gtk_box_append (GTK_BOX (box), label_new (first, NULL));
	gtk_box_append (GTK_BOX (box), label_new (second, "dim-label"));
	gtk_widget_add_css_class (gtk_widget_get_last_child (box), "caption");
	return box;
}

static GtkWidget *
profile_menu (void)
{
	GtkWidget *button = gtk_menu_button_new ();
	g_autoptr(GMenu) menu = g_menu_new ();
	g_autoptr(GMenu) leave = g_menu_new ();

	g_menu_append (menu, _("_Change Name and Email…"), "win.change-identity");
	g_menu_append (leave, _("_Sign Out"), "win.sign-out");
	g_menu_append_section (menu, NULL, G_MENU_MODEL (leave));
	gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (button), "view-more-symbolic");
	gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (button), G_MENU_MODEL (menu));
	gtk_widget_set_tooltip_text (button, _("Profile Menu"));
	gtk_widget_add_css_class (button, "flat");
	gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
	return button;
}

/* One line for each profile: who it is, what its commits say, and how it
 * stands. With one account there is one. */
static GtkWidget *
build_list (GaProfilesPage *self)
{
	GaProfileStore *store = ga_session_get_store (self->session);
	GPtrArray *profiles = ga_profile_store_get_profiles (store);
	const GaProfile *active = ga_profile_store_get_active (store);
	const GaAccount *account = ga_session_get_account (self->session);
	const GaIdentity *identity = ga_session_get_identity (self->session);
	static const char *const heads[] = { N_("Profile"), N_("Commits as"), N_("Status") };
	GtkGrid *grid;

	if (profiles->len == 0) {
		GtkWidget *none = gtk_label_new (_("There are no profiles yet."));

		gtk_label_set_wrap (GTK_LABEL (none), TRUE);
		gtk_widget_add_css_class (none, "dim-label");
		gtk_widget_add_css_class (none, "ga-card");
		return none;
	}

	grid = GTK_GRID (gtk_grid_new ());
	gtk_grid_set_column_spacing (grid, 16);
	for (int i = 0; i < (int) G_N_ELEMENTS (heads); i++) {
		GtkWidget *head = label_new (_(heads[i]), "dim-label");

		gtk_widget_add_css_class (head, "caption-heading");
		attach (grid, head, i, 0, i == 0, FALSE);
	}

	for (guint i = 0; i < profiles->len; i++) {
		const GaProfile *profile = g_ptr_array_index (profiles, i);
		gboolean is_active = profile == active;
		gboolean is_account = account != NULL && g_strcmp0 (profile->github_login, account->login) == 0;
		/* The active profile's commits say what git has now, which a
		 * terminal can have changed since the profile was written. */
		const char *name = is_active ? identity->name : profile->name;
		const char *email = is_active ? identity->email : profile->email;
		int row = 2 * (int) i + 1;
		GtkWidget *who = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
		GtkWidget *avatar = adw_avatar_new (32, NULL, TRUE);
		GtkWidget *pill = pill_new ();

		gtk_grid_attach (grid, gtk_separator_new (GTK_ORIENTATION_HORIZONTAL), 0, row, 4, 1);

		ga_avatars_show (ADW_AVATAR (avatar), profile->github_login);
		gtk_box_append (GTK_BOX (who), avatar);
		gtk_box_append (GTK_BOX (who),
				two_lines (profile->name != NULL ? profile->name : profile->github_login,
					   profile->github_login));
		gtk_widget_set_hexpand (who, TRUE);
		attach (grid, who, 0, row + 1, TRUE, FALSE);

		attach (grid, two_lines (name != NULL ? name : _("No name"), email != NULL ? email : _("No email")),
			1, row + 1, FALSE, FALSE);

		if (is_account && !account->valid)
			set_pill (GTK_LABEL (pill), _("Sign-in expired"), "warning");
		else if (is_active)
			set_pill (GTK_LABEL (pill), _("Active"), "success");
		else
			set_pill (GTK_LABEL (pill), _("Not active"), "neutral");
		attach (grid, pill, 2, row + 1, FALSE, FALSE);

		if (is_account)
			attach (grid, profile_menu (), 3, row + 1, FALSE, TRUE);
	}
	return GTK_WIDGET (grid);
}

/* Everything the list shows, as one text. */
static char *
list_text (GaProfilesPage *self)
{
	GaProfileStore *store = ga_session_get_store (self->session);
	GPtrArray *profiles = ga_profile_store_get_profiles (store);
	const GaProfile *active = ga_profile_store_get_active (store);
	const GaAccount *account = ga_session_get_account (self->session);
	const GaIdentity *identity = ga_session_get_identity (self->session);
	GString *text = g_string_new (NULL);

	g_string_append_printf (text, "%s\n%d\n%s\n%s\n", account != NULL ? account->login : "",
				account != NULL && account->valid, identity->name != NULL ? identity->name : "",
				identity->email != NULL ? identity->email : "");
	for (guint i = 0; i < profiles->len; i++) {
		const GaProfile *profile = g_ptr_array_index (profiles, i);

		g_string_append_printf (text, "%s\n%s\n%s\n%s\n%d\n", profile->id,
					profile->name != NULL ? profile->name : "",
					profile->email != NULL ? profile->email : "",
					profile->github_login != NULL ? profile->github_login : "", profile == active);
	}
	return g_string_free (text, FALSE);
}

static void
update (GaProfilesPage *self)
{
	GaState state = ga_session_get_state (self->session);
	g_autofree char *listed = NULL;

	if (state == GA_STATE_LOADING) {
		gtk_stack_set_visible_child_name (self->stack, "loading");
		return;
	}
	if (state == GA_STATE_TOOL_MISSING) {
		if (g_strcmp0 (ga_session_get_missing_tool (self->session), "git") == 0) {
			adw_status_page_set_title (self->tool_page, _("Git Is Not Installed"));
			adw_status_page_set_description (self->tool_page, _("Install the package “git”, then try again."));
		} else {
			adw_status_page_set_title (self->tool_page, _("GitHub CLI Is Not Installed"));
			adw_status_page_set_description (self->tool_page, _("Install the package “gh”, then try again."));
		}
		gtk_stack_set_visible_child_name (self->stack, "tool");
		return;
	}

	update_account (self);
	/* Not made again for nothing: that would close a menu that is open. */
	listed = list_text (self);
	if (g_strcmp0 (listed, self->listed) != 0) {
		adw_bin_set_child (self->list_bin, build_list (self));
		g_free (self->listed);
		self->listed = g_steal_pointer (&listed);
	}
	gtk_stack_set_visible_child_name (self->stack, "main");
}

static GtkWidget *
section (GtkBox *page,
	 const char *title,
	 GtkWidget *child)
{
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
	GtkWidget *heading = label_new (title, "heading");

	gtk_box_append (GTK_BOX (box), heading);
	gtk_box_append (GTK_BOX (box), child);
	gtk_accessible_update_relation (GTK_ACCESSIBLE (child), GTK_ACCESSIBLE_RELATION_LABELLED_BY, heading, NULL, -1);
	gtk_box_append (page, box);
	return box;
}

static GtkWidget *
build_account (GaProfilesPage *self)
{
	GtkWidget *card = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
	GtkWidget *top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 16);
	GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);

	gtk_widget_add_css_class (card, "card");
	gtk_widget_add_css_class (card, "ga-card");

	self->avatar = ADW_AVATAR (adw_avatar_new (56, NULL, TRUE));
	self->name_label = GTK_LABEL (label_new (NULL, "title-3"));
	self->detail_label = GTK_LABEL (label_new (NULL, "dim-label"));
	gtk_label_set_ellipsize (self->detail_label, PANGO_ELLIPSIZE_NONE);
	gtk_label_set_wrap (self->detail_label, TRUE);
	gtk_label_set_wrap_mode (self->detail_label, PANGO_WRAP_WORD_CHAR);
	gtk_widget_set_valign (text, GTK_ALIGN_CENTER);
	gtk_widget_set_hexpand (text, TRUE);
	gtk_box_append (GTK_BOX (text), GTK_WIDGET (self->name_label));
	gtk_box_append (GTK_BOX (text), GTK_WIDGET (self->detail_label));
	self->pill = GTK_LABEL (pill_new ());
	gtk_box_append (GTK_BOX (top), GTK_WIDGET (self->avatar));
	gtk_box_append (GTK_BOX (top), text);
	gtk_box_append (GTK_BOX (top), GTK_WIDGET (self->pill));

	/* Under the account, so that a narrow window has room for them. */
	self->buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign (self->buttons, GTK_ALIGN_END);
	self->sign_out_button = action_button (_("Sign _Out"), "win.sign-out", NULL);
	self->use_button = action_button (_("_Use This Account"), "win.use-account", "suggested-action");
	self->again_button = action_button (_("Sign In _Again"), "win.sign-in", "suggested-action");
	self->sign_in_button = action_button (_("_Sign In"), "win.sign-in", "suggested-action");
	gtk_box_append (GTK_BOX (self->buttons), self->sign_out_button);
	gtk_box_append (GTK_BOX (self->buttons), self->use_button);
	gtk_box_append (GTK_BOX (self->buttons), self->again_button);
	gtk_box_append (GTK_BOX (self->buttons), self->sign_in_button);

	gtk_box_append (GTK_BOX (card), top);
	gtk_box_append (GTK_BOX (card), self->buttons);
	return card;
}

static GtkWidget *
build_notice (void)
{
	GtkWidget *card = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 14);
	GtkWidget *icon = gtk_image_new_from_icon_name ("dialog-warning-symbolic");
	GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
	GtkWidget *title = label_new (_("Git is not set up to use GitHub CLI"), "heading");
	GtkWidget *detail = label_new (_("Pushing over HTTPS will ask for a password."), NULL);

	gtk_widget_add_css_class (card, "card");
	gtk_widget_add_css_class (card, "ga-card");
	gtk_widget_add_css_class (card, "ga-notice");
	gtk_widget_add_css_class (icon, "warning");
	gtk_accessible_update_property (GTK_ACCESSIBLE (icon), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Warning"), -1);
	gtk_label_set_ellipsize (GTK_LABEL (title), PANGO_ELLIPSIZE_NONE);
	gtk_label_set_wrap (GTK_LABEL (title), TRUE);
	gtk_label_set_ellipsize (GTK_LABEL (detail), PANGO_ELLIPSIZE_NONE);
	gtk_label_set_wrap (GTK_LABEL (detail), TRUE);
	gtk_widget_set_valign (text, GTK_ALIGN_CENTER);
	gtk_widget_set_hexpand (text, TRUE);
	gtk_box_append (GTK_BOX (text), title);
	gtk_box_append (GTK_BOX (text), detail);
	gtk_box_append (GTK_BOX (card), icon);
	gtk_box_append (GTK_BOX (card), text);
	gtk_box_append (GTK_BOX (card), action_button (_("Set _Up"), "win.use-account", NULL));
	return card;
}

static GtkWidget *
build_main (GaProfilesPage *self)
{
	GtkWidget *scrolled = gtk_scrolled_window_new ();
	GtkWidget *clamp = adw_clamp_new ();
	GtkWidget *page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 24);
	GtkWidget *account;

	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	adw_clamp_set_maximum_size (ADW_CLAMP (clamp), 760);
	gtk_widget_set_margin_top (page, 24);
	gtk_widget_set_margin_bottom (page, 24);
	gtk_widget_set_margin_start (page, 16);
	gtk_widget_set_margin_end (page, 16);

	account = section (GTK_BOX (page), _("Active Account"), build_account (self));
	self->notice = build_notice ();
	gtk_box_append (GTK_BOX (account), self->notice);

	self->list_bin = ADW_BIN (adw_bin_new ());
	gtk_widget_add_css_class (GTK_WIDGET (self->list_bin), "card");
	gtk_widget_set_overflow (GTK_WIDGET (self->list_bin), GTK_OVERFLOW_HIDDEN);
	section (GTK_BOX (page), _("Profiles"), GTK_WIDGET (self->list_bin));

	adw_clamp_set_child (ADW_CLAMP (clamp), page);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled), clamp);
	return scrolled;
}

static GtkWidget *
build_loading (void)
{
	GtkWidget *spinner = adw_spinner_new ();

	gtk_widget_set_size_request (spinner, 48, 48);
	gtk_widget_set_halign (spinner, GTK_ALIGN_CENTER);
	gtk_widget_set_valign (spinner, GTK_ALIGN_CENTER);
	return spinner;
}

static GtkWidget *
build_tool (GaProfilesPage *self)
{
	GtkWidget *page = adw_status_page_new ();
	GtkWidget *button = action_button (_("_Try Again"), "win.refresh", "suggested-action");

	gtk_widget_add_css_class (button, "pill");
	gtk_widget_set_halign (button, GTK_ALIGN_CENTER);
	adw_status_page_set_icon_name (ADW_STATUS_PAGE (page), "dialog-warning-symbolic");
	adw_status_page_set_child (ADW_STATUS_PAGE (page), button);
	self->tool_page = ADW_STATUS_PAGE (page);
	return page;
}

static void
ga_profiles_page_dispose (GObject *object)
{
	GaProfilesPage *self = GA_PROFILES_PAGE (object);

	g_clear_object (&self->session);
	g_clear_pointer (&self->listed, g_free);
	G_OBJECT_CLASS (ga_profiles_page_parent_class)->dispose (object);
}

static void
ga_profiles_page_class_init (GaProfilesPageClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = ga_profiles_page_dispose;
}

static void
ga_profiles_page_init (GaProfilesPage *self)
{
}

GtkWidget *
ga_profiles_page_new (GaSession *session)
{
	GaProfilesPage *self;

	g_return_val_if_fail (GA_IS_SESSION (session), NULL);

	self = g_object_new (GA_TYPE_PROFILES_PAGE, NULL);
	self->session = g_object_ref (session);
	self->stack = GTK_STACK (gtk_stack_new ());
	gtk_stack_set_transition_type (self->stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	gtk_stack_add_named (self->stack, build_loading (), "loading");
	gtk_stack_add_named (self->stack, build_tool (self), "tool");
	gtk_stack_add_named (self->stack, build_main (self), "main");
	adw_bin_set_child (ADW_BIN (self), GTK_WIDGET (self->stack));

	g_signal_connect_object (session, "changed", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	update (self);
	return GTK_WIDGET (self);
}
