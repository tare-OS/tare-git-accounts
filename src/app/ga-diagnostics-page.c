/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-diagnostics-page.h"

#include <glib/gi18n.h>

typedef enum {
	CHECK_OK,
	CHECK_WARNING,
	CHECK_PROBLEM,
	CHECK_NOTHING	/* nothing to say: not checked yet, or nobody is signed in */
} Check;

typedef struct {
	AdwActionRow	*row;
	GtkImage	*icon;
	GtkWidget	*button;	/* what puts it right, or NULL */
} Line;

struct _GaDiagnosticsPage {
	AdwBin parent_instance;

	GaSession	*session;
	Line		 git;
	Line		 gh;
	Line		 account;
	Line		 token;
	Line		 helper;
	Line		 identity;
};

G_DEFINE_FINAL_TYPE (GaDiagnosticsPage, ga_diagnostics_page, ADW_TYPE_BIN)

static void
set_line (Line *line,
	  Check check,
	  const char *title,
	  const char *subtitle,
	  gboolean with_button)
{
	static const struct {
		const char *icon;
		const char *css_class;
		const char *name;
	} looks[] = {
		[CHECK_OK] = { "object-select-symbolic", "success", N_("In order") },
		[CHECK_WARNING] = { "dialog-warning-symbolic", "warning", N_("Warning") },
		[CHECK_PROBLEM] = { "dialog-error-symbolic", "error", N_("Problem") },
		[CHECK_NOTHING] = { "dialog-information-symbolic", "dim-label", N_("Information") },
	};

	gtk_image_set_from_icon_name (line->icon, looks[check].icon);
	for (gsize i = 0; i < G_N_ELEMENTS (looks); i++)
		gtk_widget_remove_css_class (GTK_WIDGET (line->icon), looks[i].css_class);
	gtk_widget_add_css_class (GTK_WIDGET (line->icon), looks[check].css_class);
	gtk_accessible_update_property (GTK_ACCESSIBLE (line->icon), GTK_ACCESSIBLE_PROPERTY_LABEL,
					_(looks[check].name), -1);
	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (line->row), title);
	adw_action_row_set_subtitle (line->row, subtitle != NULL ? subtitle : "");
	if (line->button != NULL)
		gtk_widget_set_visible (line->button, with_button);
	gtk_widget_set_visible (GTK_WIDGET (line->row), TRUE);
}

static void
hide_line (Line *line)
{
	gtk_widget_set_visible (GTK_WIDGET (line->row), FALSE);
}

/* NULL for a tool that did not say its version: the line then says only
 * that it is installed. */
static char *
version_text (const char *version)
{
	if (version == NULL)
		return NULL;
	/* Translators: %s is a version number, such as 2.53.0. */
	return g_strdup_printf (_("Version %s"), version);
}

static void
update_tools (GaDiagnosticsPage *self,
	      GaState state)
{
	const char *missing = state == GA_STATE_TOOL_MISSING ? ga_session_get_missing_tool (self->session) : NULL;
	g_autofree char *git_version = version_text (ga_session_get_git_version (self->session));
	g_autofree char *gh_version = version_text (ga_session_get_gh_version (self->session));

	if (state == GA_STATE_LOADING) {
		set_line (&self->git, CHECK_NOTHING, _("Looking for git…"), NULL, FALSE);
		set_line (&self->gh, CHECK_NOTHING, _("Looking for GitHub CLI…"), NULL, FALSE);
		return;
	}
	if (g_strcmp0 (missing, "git") == 0) {
		set_line (&self->git, CHECK_PROBLEM, _("Git is not installed"), _("Install the package “git”."), FALSE);
		/* Not looked for: nothing works without git. */
		hide_line (&self->gh);
		return;
	}
	set_line (&self->git, CHECK_OK, _("Git is installed"), git_version, FALSE);
	if (missing != NULL)
		set_line (&self->gh, CHECK_PROBLEM, _("GitHub CLI is not installed"), _("Install the package “gh”."), FALSE);
	else
		set_line (&self->gh, CHECK_OK, _("GitHub CLI is installed"), gh_version, FALSE);
}

static void
update (GaDiagnosticsPage *self)
{
	GaState state = ga_session_get_state (self->session);
	const GaAccount *account = ga_session_get_account (self->session);
	const GaIdentity *identity = ga_session_get_identity (self->session);
	gboolean signed_in = state == GA_STATE_SIGNED_IN;
	g_autofree char *text = NULL;

	update_tools (self, state);
	if (state == GA_STATE_LOADING || state == GA_STATE_TOOL_MISSING) {
		hide_line (&self->account);
		hide_line (&self->token);
		hide_line (&self->helper);
		hide_line (&self->identity);
		return;
	}

	if (account == NULL) {
		set_line (&self->account, CHECK_NOTHING, _("No account is signed in"), NULL, FALSE);
		hide_line (&self->token);
	} else {
		/* Translators: %s is the login of a GitHub account. */
		text = g_strdup_printf (_("Signed in to GitHub as %s"), account->login);
		if (account->valid)
			set_line (&self->account, CHECK_OK, text, NULL, FALSE);
		else
			set_line (&self->account, CHECK_WARNING, _("The sign-in is no longer valid"), text, signed_in);
		g_clear_pointer (&text, g_free);

		if (account->in_keyring) {
			set_line (&self->token, CHECK_OK, _("The sign-in is kept in the keyring"), NULL, FALSE);
		} else {
			/* Translators: %s is where the GitHub CLI keeps the
			 * sign-in, in its own words: a file's path, or the
			 * name of a variable. */
			if (account->token_source != NULL)
				text = g_strdup_printf (_("It is kept in %s. Anyone who can read your files can use your account."),
							account->token_source);
			set_line (&self->token, CHECK_WARNING, _("The sign-in is not in the keyring"),
				  text != NULL ? text : _("Anyone who can read your files can use your account."), FALSE);
			g_clear_pointer (&text, g_free);
		}
	}

	if (ga_session_get_git_uses_gh (self->session))
		set_line (&self->helper, CHECK_OK, _("Git uses GitHub CLI for github.com"),
			  _("Pushing and pulling over HTTPS ask for no password."), FALSE);
	else if (account != NULL)
		set_line (&self->helper, CHECK_WARNING, _("Git is not set up to use GitHub CLI"),
			  _("Pushing over HTTPS will ask for a password."), signed_in);
	else
		set_line (&self->helper, CHECK_NOTHING, _("Git is not set up to use GitHub CLI"),
			  _("Signing in sets it up."), FALSE);

	if (identity->name != NULL && identity->email != NULL) {
		text = g_strdup_printf ("%s <%s>", identity->name, identity->email);
		set_line (&self->identity, CHECK_OK, _("Commits have a name and an email"), text, signed_in);
	} else {
		set_line (&self->identity, CHECK_WARNING,
			  identity->name == NULL && identity->email == NULL ? _("Git has no name and no email for commits")
			  : identity->name == NULL ? _("Git has no name for commits")
						   : _("Git has no email for commits"),
			  _("Git refuses to commit without them."), signed_in);
	}
}

static void
add_line (Line *line,
	  GtkWidget *group,
	  const char *button_label,
	  const char *action)
{
	GtkWidget *row = adw_action_row_new ();
	GtkWidget *icon = gtk_image_new ();

	/* The words can be gh's own: they are not markup. */
	adw_preferences_row_set_use_markup (ADW_PREFERENCES_ROW (row), FALSE);
	adw_action_row_set_subtitle_selectable (ADW_ACTION_ROW (row), TRUE);
	adw_action_row_add_prefix (ADW_ACTION_ROW (row), icon);
	line->row = ADW_ACTION_ROW (row);
	line->icon = GTK_IMAGE (icon);
	if (button_label != NULL) {
		line->button = gtk_button_new_with_mnemonic (button_label);
		gtk_actionable_set_action_name (GTK_ACTIONABLE (line->button), action);
		gtk_widget_set_valign (line->button, GTK_ALIGN_CENTER);
		adw_action_row_add_suffix (ADW_ACTION_ROW (row), line->button);
	}
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (group), row);
}

static void
ga_diagnostics_page_dispose (GObject *object)
{
	GaDiagnosticsPage *self = GA_DIAGNOSTICS_PAGE (object);

	g_clear_object (&self->session);
	G_OBJECT_CLASS (ga_diagnostics_page_parent_class)->dispose (object);
}

static void
ga_diagnostics_page_class_init (GaDiagnosticsPageClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = ga_diagnostics_page_dispose;
}

static void
ga_diagnostics_page_init (GaDiagnosticsPage *self)
{
}

GtkWidget *
ga_diagnostics_page_new (GaSession *session)
{
	GaDiagnosticsPage *self;
	GtkWidget *page = adw_preferences_page_new ();
	GtkWidget *tools = adw_preferences_group_new ();
	GtkWidget *account = adw_preferences_group_new ();
	GtkWidget *again = gtk_button_new_with_mnemonic (_("_Check Again"));

	g_return_val_if_fail (GA_IS_SESSION (session), NULL);

	self = g_object_new (GA_TYPE_DIAGNOSTICS_PAGE, NULL);
	self->session = g_object_ref (session);

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (tools), _("Tools"));
	adw_preferences_group_set_description (ADW_PREFERENCES_GROUP (tools),
					       _("Git Accounts runs git and the GitHub CLI, and shows what they say."));
	gtk_actionable_set_action_name (GTK_ACTIONABLE (again), "win.refresh");
	gtk_widget_add_css_class (again, "flat");
	gtk_widget_set_valign (again, GTK_ALIGN_CENTER);
	adw_preferences_group_set_header_suffix (ADW_PREFERENCES_GROUP (tools), again);
	add_line (&self->git, tools, NULL, NULL);
	add_line (&self->gh, tools, NULL, NULL);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (tools));

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (account), _("Account and Git"));
	add_line (&self->account, account, _("Sign In _Again"), "win.sign-in");
	add_line (&self->token, account, NULL, NULL);
	add_line (&self->helper, account, _("Set _Up"), "win.use-account");
	add_line (&self->identity, account, _("_Change…"), "win.change-identity");
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (account));

	adw_bin_set_child (ADW_BIN (self), page);
	g_signal_connect_object (session, "changed", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	update (self);
	return GTK_WIDGET (self);
}
