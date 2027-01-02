/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-diagnostics-page.h"

#include <glib/gi18n.h>

#include "ga-profiles-page.h"
#include "ga-repository.h"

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
	Line		 step;		/* gh uses one account, and git has the name and email of another */

	/* The folder that was chosen, and what git said of it. */
	GtkWidget	*choose_button;
	Line		 folder_line;
	Line		 name_line;
	Line		 email_line;
	Line		 remote_line;
	char		*folder;
	GaRepository	*repository;	/* NULL until git has answered */
	char		*check_problem;	/* why it has not, when it will not */
	GCancellable	*checking;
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

/* A path as a person writes it. */
static char *
shown_path (const char *path)
{
	const char *home = g_get_home_dir ();
	gsize length = strlen (home);

	if (length > 1 && g_str_has_prefix (path, home) && (path[length] == '/' || path[length] == '\0'))
		return g_strconcat ("~", path + length, NULL);
	return g_strdup (path);
}

/* The name or the email a commit in the folder would have. */
static void
set_value_line (Line *line,
		const char *value,
		const char *origin,
		gboolean local,
		gboolean compared,
		const char *in_use,
		gboolean is_email)
{
	g_autofree char *title = NULL;
	g_autofree char *path = origin != NULL ? shown_path (origin) : NULL;
	g_autofree char *from = NULL;
	g_autofree char *subtitle = NULL;
	gboolean same;

	if (value == NULL) {
		set_line (line, CHECK_WARNING,
			  is_email ? _("Git has no email for commits there") : _("Git has no name for commits there"),
			  _("Git refuses to commit without one."), FALSE);
		return;
	}
	/* Translators: a name, as git writes it in a commit. */
	title = is_email ? g_strdup_printf (_("Email: %s"), value) : g_strdup_printf (_("Name: %s"), value);
	if (local)
		from = g_strdup (_("From this repository’s own settings"));
	else if (path != NULL)
		/* Translators: %s is the path of a file of git's settings. */
		from = g_strdup_printf (_("From %s"), path);
	if (!compared) {
		set_line (line, CHECK_NOTHING, title, from, FALSE);
		return;
	}
	same = in_use != NULL && (is_email ? g_ascii_strcasecmp (value, in_use) == 0 : g_str_equal (value, in_use));
	if (same) {
		set_line (line, CHECK_OK, title, from, FALSE);
		return;
	}
	if (in_use == NULL)
		subtitle = g_strdup_printf ("%s%s%s", from != NULL ? from : "", from != NULL ? ". " : "",
					    is_email ? _("The profile in use has no email.")
						     : _("The profile in use has no name."));
	else
		subtitle = g_strdup_printf ("%s%s%s", from != NULL ? from : "", from != NULL ? ". " : "",
					    is_email ? _("Not the email of the profile in use.")
						     : _("Not the name of the profile in use."));
	set_line (line, CHECK_WARNING, title, subtitle, FALSE);
}

/* What was found in the folder that was chosen. gh's account and the profile
 * in use are the session's, as they are now. */
static void
update_repository (GaDiagnosticsPage *self)
{
	const GaRepository *found = self->repository;
	const GaAccount *account = ga_session_get_account (self->session);
	const GaProfile *in_use = ga_session_get_profile_in_use (self->session);
	g_autofree char *path = self->folder != NULL ? shown_path (self->folder) : NULL;
	g_autofree char *text = NULL;

	hide_line (&self->name_line);
	hide_line (&self->email_line);
	hide_line (&self->remote_line);
	if (self->folder == NULL) {
		set_line (&self->folder_line, CHECK_NOTHING, _("No repository was checked"),
			  _("A check says whose name and email a commit there would have, and who a push would be made as."),
			  FALSE);
		return;
	}
	if (found == NULL) {
		if (self->check_problem != NULL)
			set_line (&self->folder_line, CHECK_PROBLEM, _("The folder could not be checked"),
				  self->check_problem, FALSE);
		else
			set_line (&self->folder_line, CHECK_NOTHING, _("Checking…"), path, FALSE);
		return;
	}
	if (!found->is_repository) {
		set_line (&self->folder_line, CHECK_NOTHING, _("Not in a git repository"), path, FALSE);
		return;
	}
	set_line (&self->folder_line, CHECK_OK, _("A git repository"), path, FALSE);
	set_value_line (&self->name_line, found->name, found->name_origin, found->name_local, in_use != NULL,
			in_use != NULL ? in_use->name : NULL, FALSE);
	set_value_line (&self->email_line, found->email, found->email_origin, found->email_local, in_use != NULL,
			in_use != NULL ? in_use->email : NULL, TRUE);

	if (found->remote == NULL) {
		set_line (&self->remote_line, CHECK_NOTHING, _("No remote"), _("There is nowhere to push to."), FALSE);
		return;
	}
	switch (found->remote_kind) {
	case GA_REMOTE_GITHUB_HTTPS:
		if (found->remote_has_account) {
			/* Translators: %s is the address of a remote of a git repository. */
			text = g_strdup_printf (_("%s. Git uses what the address has, and may not ask GitHub CLI."),
						found->remote);
			set_line (&self->remote_line, CHECK_WARNING, _("The remote’s address has an account of its own"),
				  text, FALSE);
		} else if (account == NULL) {
			set_line (&self->remote_line, CHECK_WARNING, _("No account is signed in for pushes"),
				  found->remote, FALSE);
		} else if (!ga_session_get_git_uses_gh (self->session)) {
			/* The line of git's use of gh says the rest. */
			set_line (&self->remote_line, CHECK_NOTHING, _("A remote of github.com over HTTPS"),
				  found->remote, FALSE);
		} else {
			/* Translators: %s is the login of a GitHub account. */
			text = g_strdup_printf (_("Pushes are made as %s"), account->login);
			set_line (&self->remote_line, account->rejected ? CHECK_WARNING : CHECK_OK, text, found->remote,
				  FALSE);
		}
		break;
	case GA_REMOTE_GITHUB_SSH:
		set_line (&self->remote_line, CHECK_NOTHING, _("Pushes use an SSH key, and not this sign-in"),
			  found->remote, FALSE);
		break;
	default:
		/* Translators: %s is the address of a remote of a git repository. */
		text = g_strdup_printf (_("%s. This sign-in is not used there."), found->remote);
		set_line (&self->remote_line, CHECK_NOTHING, _("The remote is not on github.com"), text, FALSE);
		break;
	}
}

typedef struct {
	GaDiagnosticsPage	*page;
	GCancellable		*cancellable;
} CheckCall;

static void
checked_cb (GObject *source,
	    GAsyncResult *res,
	    gpointer user_data)
{
	CheckCall *call = user_data;
	g_autoptr(GaDiagnosticsPage) self = call->page;
	g_autoptr(GCancellable) cancellable = call->cancellable;
	g_autoptr(GError) error = NULL;
	GaRepository *found = ga_repository_check_finish (res, &error);

	g_free (call);
	/* One that another check took the place of, or the page's end. */
	if (self->checking != cancellable) {
		ga_repository_free (found);
		return;
	}
	g_clear_object (&self->checking);
	g_clear_pointer (&self->check_problem, g_free);
	if (found == NULL) {
		g_clear_pointer (&self->repository, ga_repository_free);
		self->check_problem = g_strdup (error->message);
	} else {
		ga_repository_free (self->repository);
		self->repository = found;
	}
	update_repository (self);
}

/* Asks git of the folder again. What was found stays until git answers. */
static void
check_again (GaDiagnosticsPage *self)
{
	CheckCall *call;

	if (self->folder == NULL)
		return;
	if (self->checking != NULL)
		g_cancellable_cancel (self->checking);
	g_clear_object (&self->checking);
	self->checking = g_cancellable_new ();
	call = g_new0 (CheckCall, 1);
	call->page = g_object_ref (self);
	call->cancellable = g_object_ref (self->checking);
	ga_repository_check_async (self->folder, self->checking, checked_cb, call);
}

void
ga_diagnostics_page_check (GaDiagnosticsPage *self,
			   const char *folder)
{
	g_return_if_fail (GA_IS_DIAGNOSTICS_PAGE (self));
	g_return_if_fail (folder != NULL);

	if (g_strcmp0 (folder, self->folder) != 0) {
		g_free (self->folder);
		self->folder = g_strdup (folder);
		g_clear_pointer (&self->repository, ga_repository_free);
		g_clear_pointer (&self->check_problem, g_free);
	}
	check_again (self);
	update_repository (self);
}

static void
chosen_cb (GObject *source,
	   GAsyncResult *res,
	   gpointer user_data)
{
	g_autoptr(GaDiagnosticsPage) self = user_data;
	g_autoptr(GFile) folder = gtk_file_dialog_select_folder_finish (GTK_FILE_DIALOG (source), res, NULL);
	g_autofree char *path = folder != NULL ? g_file_get_path (folder) : NULL;

	/* Left, or a folder that is nowhere on this computer. */
	if (path != NULL)
		ga_diagnostics_page_check (self, path);
}

static void
choose_cb (GaDiagnosticsPage *self)
{
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new ();
	GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));

	gtk_file_dialog_set_title (dialog, _("Check a Repository"));
	gtk_file_dialog_set_accept_label (dialog, _("_Check"));
	gtk_file_dialog_set_modal (dialog, TRUE);
	if (self->folder != NULL) {
		g_autoptr(GFile) last = g_file_new_for_path (self->folder);

		gtk_file_dialog_set_initial_folder (dialog, last);
	}
	gtk_file_dialog_select_folder (dialog, GTK_IS_WINDOW (root) ? GTK_WINDOW (root) : NULL, NULL, chosen_cb,
				       g_object_ref (self));
}

static void
window_active_cb (GaDiagnosticsPage *self,
		  GParamSpec *pspec,
		  GtkWindow *window)
{
	/* A terminal can have changed the repository too. */
	if (gtk_window_is_active (window))
		check_again (self);
}

static void
realize_cb (GaDiagnosticsPage *self)
{
	GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));

	if (GTK_IS_WINDOW (root))
		g_signal_connect_object (root, "notify::is-active", G_CALLBACK (window_active_cb), self,
					 G_CONNECT_SWAPPED);
}

static void
unrealize_cb (GaDiagnosticsPage *self)
{
	GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));

	if (root != NULL)
		g_signal_handlers_disconnect_by_func (root, window_active_cb, self);
}

static void
update (GaDiagnosticsPage *self)
{
	GaState state = ga_session_get_state (self->session);
	const GaAccount *account = ga_session_get_account (self->session);
	const GaIdentity *identity = ga_session_get_identity (self->session);
	const GaProfile *in_use = ga_session_get_profile_in_use (self->session);
	gboolean signed_in = state == GA_STATE_SIGNED_IN;
	gboolean at_rest = signed_in || state == GA_STATE_FOUND_ACCOUNT;
	/* With nobody signed in the change is to git alone. */
	gboolean can_change = signed_in || state == GA_STATE_SIGNED_OUT;
	g_autofree char *step = ga_out_of_step_text (self->session);
	g_autofree char *text = NULL;

	update_tools (self, state);
	update_repository (self);
	gtk_widget_set_sensitive (self->choose_button, state != GA_STATE_TOOL_MISSING ||
						       g_strcmp0 (ga_session_get_missing_tool (self->session), "git") != 0);
	if (state == GA_STATE_LOADING || state == GA_STATE_TOOL_MISSING) {
		hide_line (&self->account);
		hide_line (&self->token);
		hide_line (&self->helper);
		hide_line (&self->identity);
		hide_line (&self->step);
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
		else if (account->rejected)
			set_line (&self->account, CHECK_WARNING, _("The sign-in is no longer valid"), text, signed_in);
		else
			/* As with no network: nothing is known to be wrong. */
			set_line (&self->account, CHECK_NOTHING, text,
				  _("GitHub could not be reached to check the sign-in."), FALSE);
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

	if (step != NULL) {
		/* Whose the name and email are is the question, before whether
		 * there are any: one line, with the way out of it. */
		const GaProfile *profile = ga_profile_store_find_login (ga_session_get_store (self->session),
									 account->login);
		g_autofree char *label = NULL;

		hide_line (&self->identity);
		if (profile != NULL) {
			/* Translators: %s is the login of a GitHub account. */
			label = g_strdup_printf (_("Use %s’s Name and Email"), account->login);
			gtk_actionable_set_action_name (GTK_ACTIONABLE (self->step.button), "win.switch");
			gtk_actionable_set_action_target (GTK_ACTIONABLE (self->step.button), "s", profile->id);
		} else {
			label = g_strdup (_("Use This Account"));
			gtk_actionable_set_action_name (GTK_ACTIONABLE (self->step.button), "win.use-account");
			gtk_actionable_set_action_target (GTK_ACTIONABLE (self->step.button), "s", "");
		}
		gtk_button_set_label (GTK_BUTTON (self->step.button), label);
		set_line (&self->step, CHECK_WARNING, _("Git and GitHub CLI are not on the same account"), step,
			  at_rest && !account->rejected);
		return;
	}
	hide_line (&self->step);
	/* The name and email git has are the ones of the profile in use. */
	gtk_actionable_set_action_target (GTK_ACTIONABLE (self->identity.button), "s",
					  in_use != NULL ? in_use->id : "");
	if (identity->name != NULL && identity->email != NULL) {
		text = g_strdup_printf ("%s <%s>", identity->name, identity->email);
		set_line (&self->identity, CHECK_OK, _("Commits have a name and an email"), text, can_change);
	} else {
		set_line (&self->identity, CHECK_WARNING,
			  identity->name == NULL && identity->email == NULL ? _("Git has no name and no email for commits")
			  : identity->name == NULL ? _("Git has no name for commits")
						   : _("Git has no email for commits"),
			  _("Git refuses to commit without them."), can_change);
	}
}

/* A button's action is one of the window's, here for the account gh uses. */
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
		gtk_actionable_set_action_target (GTK_ACTIONABLE (line->button), "s", "");
		gtk_widget_set_valign (line->button, GTK_ALIGN_CENTER);
		adw_action_row_add_suffix (ADW_ACTION_ROW (row), line->button);
	}
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (group), row);
}

static void
ga_diagnostics_page_dispose (GObject *object)
{
	GaDiagnosticsPage *self = GA_DIAGNOSTICS_PAGE (object);

	if (self->checking != NULL)
		g_cancellable_cancel (self->checking);
	g_clear_object (&self->checking);
	g_clear_object (&self->session);
	g_clear_pointer (&self->repository, ga_repository_free);
	g_clear_pointer (&self->folder, g_free);
	g_clear_pointer (&self->check_problem, g_free);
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
	GtkWidget *repository = adw_preferences_group_new ();
	GtkWidget *again = gtk_button_new_from_icon_name ("view-refresh-symbolic");

	g_return_val_if_fail (GA_IS_SESSION (session), NULL);

	self = g_object_new (GA_TYPE_DIAGNOSTICS_PAGE, NULL);
	self->session = g_object_ref (session);

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (tools), _("Tools"));
	gtk_widget_set_tooltip_text (again, _("Check Again"));
	gtk_actionable_set_action_name (GTK_ACTIONABLE (again), "win.refresh");
	gtk_widget_add_css_class (again, "flat");
	gtk_widget_set_valign (again, GTK_ALIGN_CENTER);
	adw_preferences_group_set_header_suffix (ADW_PREFERENCES_GROUP (tools), again);
	add_line (&self->git, tools, NULL, NULL);
	add_line (&self->gh, tools, NULL, NULL);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (tools));

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (account), _("Account and Git"));
	add_line (&self->account, account, _("Sign In _Again"), "win.sign-in-again");
	add_line (&self->token, account, NULL, NULL);
	add_line (&self->helper, account, _("Set _Up"), "win.use-account");
	add_line (&self->identity, account, _("_Change…"), "win.change-identity");
	/* What its button does is set with what it says. */
	add_line (&self->step, account, "", "win.switch");
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (account));

	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (repository), _("Repository"));
	self->choose_button = gtk_button_new_from_icon_name ("folder-symbolic");
	gtk_widget_add_css_class (self->choose_button, "flat");
	gtk_widget_add_css_class (self->choose_button, "ga-header-icon");
	gtk_widget_set_valign (self->choose_button, GTK_ALIGN_CENTER);
	/* As far in from the edge as the "+" of the Profiles page. */
	gtk_widget_set_margin_end (self->choose_button, 15);
	gtk_widget_set_tooltip_text (self->choose_button, _("Check a Repository"));
	gtk_accessible_update_property (GTK_ACCESSIBLE (self->choose_button), GTK_ACCESSIBLE_PROPERTY_LABEL,
					_("Check a Repository"), -1);
	g_signal_connect_swapped (self->choose_button, "clicked", G_CALLBACK (choose_cb), self);
	adw_preferences_group_set_header_suffix (ADW_PREFERENCES_GROUP (repository), self->choose_button);
	add_line (&self->folder_line, repository, NULL, NULL);
	add_line (&self->name_line, repository, NULL, NULL);
	add_line (&self->email_line, repository, NULL, NULL);
	add_line (&self->remote_line, repository, NULL, NULL);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (repository));
	g_signal_connect (self, "realize", G_CALLBACK (realize_cb), NULL);
	g_signal_connect (self, "unrealize", G_CALLBACK (unrealize_cb), NULL);

	adw_bin_set_child (ADW_BIN (self), page);
	g_signal_connect_object (session, "changed", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	update (self);
	return GTK_WIDGET (self);
}
