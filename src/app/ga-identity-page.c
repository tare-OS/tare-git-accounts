/* SPDX-License-Identifier: MIT */

#include "ga-identity-page.h"

#include <glib/gi18n.h>

struct _GaIdentityPage {
	AdwBin parent_instance;

	GaSession	*session;
	GaIdentityOffer	*offer;		/* NULL when nobody is signed in */

	/* What can be kept: what git has, or, for a profile that is not in
	 * use, what the profile has. The session keeps git's when it is given
	 * nothing; the profile's is given to it as it is. */
	char		*kept_name;
	char		*kept_email;
	gboolean	 kept_is_gits;
	GtkCheckButton	*keep_name;	/* NULL when there is no name to keep */
	AdwEntryRow	*name_entry;
	GtkCheckButton	*keep_email;	/* NULL when there is no email to keep */
	GPtrArray	*offer_checks;	/* GtkCheckButton, one for each of the offer's emails that is shown */
	GPtrArray	*offer_emails;	/* the email of each */
	GtkCheckButton	*other_check;	/* NULL when there is no other email to choose */
	AdwEntryRow	*other_entry;
	GtkWidget	*apply_button;
};

G_DEFINE_FINAL_TYPE (GaIdentityPage, ga_identity_page, ADW_TYPE_BIN)

/* The name to write, or NULL to keep git's. */
static const char *
chosen_name (GaIdentityPage *self)
{
	if (self->keep_name != NULL && gtk_check_button_get_active (self->keep_name))
		return self->kept_is_gits ? NULL : self->kept_name;
	return gtk_editable_get_text (GTK_EDITABLE (self->name_entry));
}

/* The email to write, or NULL to keep git's. */
static const char *
chosen_email (GaIdentityPage *self)
{
	if (self->keep_email != NULL && gtk_check_button_get_active (self->keep_email))
		return self->kept_is_gits ? NULL : self->kept_email;
	for (guint i = 0; i < self->offer_checks->len; i++)
		if (gtk_check_button_get_active (g_ptr_array_index (self->offer_checks, i)))
			return g_ptr_array_index (self->offer_emails, i);
	return gtk_editable_get_text (GTK_EDITABLE (self->other_entry));
}

static gboolean
can_be_written (const char *value,
		gboolean is_email)
{
	g_autofree char *clean = NULL;

	if (value == NULL)
		return TRUE;
	clean = ga_identity_clean (value, is_email, NULL);
	return clean != NULL;
}

static void
update_apply (GaIdentityPage *self)
{
	/* The choices are set while the page is made, before its button is. */
	if (self->apply_button == NULL)
		return;
	gtk_widget_set_sensitive (self->apply_button,
				  can_be_written (chosen_name (self), FALSE) &&
				  can_be_written (chosen_email (self), TRUE));
}

static void
apply_cb (GaIdentityPage *self)
{
	if (!gtk_widget_get_sensitive (self->apply_button))
		return;
	ga_session_apply_identity (self->session, chosen_name (self), chosen_email (self));
}

static void
cancel_cb (GaIdentityPage *self)
{
	ga_session_cancel (self->session);
}

/* Typing in a field chooses it. */
static void
name_typed_cb (GaIdentityPage *self)
{
	GtkWidget *check = g_object_get_data (G_OBJECT (self->name_entry), "check");

	if (check != NULL)
		gtk_check_button_set_active (GTK_CHECK_BUTTON (check), TRUE);
	update_apply (self);
}

static void
other_typed_cb (GaIdentityPage *self)
{
	if (self->other_check != NULL)
		gtk_check_button_set_active (self->other_check, TRUE);
	update_apply (self);
}

static GtkCheckButton *
radio_new (GtkCheckButton *group,
	   GaIdentityPage *self)
{
	GtkCheckButton *check = GTK_CHECK_BUTTON (gtk_check_button_new ());

	gtk_widget_set_valign (GTK_WIDGET (check), GTK_ALIGN_CENTER);
	if (group != NULL)
		gtk_check_button_set_group (check, group);
	g_signal_connect_swapped (check, "toggled", G_CALLBACK (update_apply), self);
	return check;
}

/* A row to choose, with its radio button. */
static GtkCheckButton *
add_choice (AdwPreferencesGroup *group,
	    GtkCheckButton *radio_group,
	    const char *title,
	    const char *subtitle,
	    GaIdentityPage *self)
{
	GtkWidget *row = adw_action_row_new ();
	GtkCheckButton *check = radio_new (radio_group, self);

	/* A name or an address is not markup. */
	adw_preferences_row_set_use_markup (ADW_PREFERENCES_ROW (row), FALSE);
	adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), title);
	adw_action_row_set_subtitle (ADW_ACTION_ROW (row), subtitle);
	adw_action_row_add_prefix (ADW_ACTION_ROW (row), GTK_WIDGET (check));
	adw_action_row_set_activatable_widget (ADW_ACTION_ROW (row), GTK_WIDGET (check));
	adw_preferences_group_add (group, row);
	return check;
}

/* What an email of the offer is, by its place in it. */
static const char *
about_email (const GaUser *user,
	     const char *email,
	     guint place)
{
	if (place == 0)
		return _("From GitHub, and keeps your own address private");
	if (user->email != NULL && g_ascii_strcasecmp (user->email, email) == 0)
		return _("Your public email on GitHub");
	return _("Your own email on GitHub, which anyone can then see in your commits");
}

static void
build (GaIdentityPage *self)
{
	const GaUser *user = ga_session_get_user (self->session);
	const GaIdentity *git = ga_session_get_identity (self->session);
	const GaProfile *profile = user == NULL ? NULL :
				   ga_profile_store_find_login (ga_session_get_store (self->session), user->login);
	const char *keep_text = _("Keep what git has now");
	GtkWidget *page = adw_preferences_page_new ();
	GtkWidget *intro = adw_preferences_group_new ();
	GtkWidget *names = adw_preferences_group_new ();
	GtkWidget *emails = adw_preferences_group_new ();
	GtkWidget *buttons_group = adw_preferences_group_new ();
	GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *cancel = gtk_button_new_with_mnemonic (_("_Cancel"));
	g_autofree char *intro_text = NULL;
	g_autofree char *intro_markup = NULL;
	GtkCheckButton *first_email = NULL;
	GtkCheckButton *name_check = NULL;

	if (user != NULL)
		self->offer = ga_identity_offer (user);

	if (ga_session_can_keep_identity (self->session)) {
		/* What git has is this profile's, or nobody's yet. */
		self->kept_name = g_strdup (git->name);
		self->kept_email = g_strdup (git->email);
		self->kept_is_gits = TRUE;
	} else if (profile != NULL) {
		/* A profile that is not in use: git has another's. */
		self->kept_name = g_strdup (profile->name);
		self->kept_email = g_strdup (profile->email);
		keep_text = _("Keep what the profile has now");
	}
	/* Else one more profile: what git has stays in the profile in use,
	 * and there is nothing to keep. */

	if (user == NULL)
		intro_text = g_strdup (_("Git writes this name and email in every commit you make."));
	else if (!self->kept_is_gits && profile != NULL)
		/* Translators: %s is the login of a GitHub account. */
		intro_text = g_strdup_printf (_("The name and email of %s. Git writes them in every commit you make "
						"once you switch to this profile."),
					      user->login);
	else
		/* Translators: %s is the login of a GitHub account. */
		intro_text = g_strdup_printf (_("Signed in as %s. Git writes this name and email in every commit "
						"you make."),
					      user->login);
	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (intro), _("Your Git Identity"));
	/* A group's description is read as markup, and the login is not ours. */
	intro_markup = g_markup_escape_text (intro_text, -1);
	adw_preferences_group_set_description (ADW_PREFERENCES_GROUP (intro), intro_markup);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (intro));

	/* The name: what there is is kept unless the person chooses the other. */
	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (names), _("Name"));
	self->name_entry = ADW_ENTRY_ROW (adw_entry_row_new ());
	if (self->kept_name != NULL) {
		self->keep_name = add_choice (ADW_PREFERENCES_GROUP (names), NULL, self->kept_name, keep_text, self);
		name_check = radio_new (self->keep_name, self);
		adw_entry_row_add_prefix (self->name_entry, GTK_WIDGET (name_check));
		g_object_set_data (G_OBJECT (self->name_entry), "check", name_check);
		adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->name_entry), _("Another name"));
		gtk_check_button_set_active (self->keep_name, TRUE);
	} else {
		adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->name_entry), _("Name"));
	}
	if (self->offer != NULL)
		gtk_editable_set_text (GTK_EDITABLE (self->name_entry), self->offer->name);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (names), GTK_WIDGET (self->name_entry));
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (names));

	/* The email: git's, then GitHub's private address, then the account's
	 * own, then the public one, then any other. */
	adw_preferences_group_set_title (ADW_PREFERENCES_GROUP (emails), _("Email"));
	if (self->kept_email != NULL) {
		self->keep_email = add_choice (ADW_PREFERENCES_GROUP (emails), NULL, self->kept_email, keep_text,
					       self);
		first_email = self->keep_email;
	}
	for (guint i = 0; self->offer != NULL && self->offer->emails[i] != NULL; i++) {
		GtkCheckButton *check;

		/* What there is already is offered once, as the one to keep. */
		if (self->kept_email != NULL && g_ascii_strcasecmp (self->kept_email, self->offer->emails[i]) == 0)
			continue;
		check = add_choice (ADW_PREFERENCES_GROUP (emails), first_email, self->offer->emails[i],
				    about_email (user, self->offer->emails[i], i), self);
		if (first_email == NULL)
			first_email = check;
		g_ptr_array_add (self->offer_checks, check);
		g_ptr_array_add (self->offer_emails, self->offer->emails[i]);
	}
	self->other_entry = ADW_ENTRY_ROW (adw_entry_row_new ());
	if (first_email != NULL) {
		self->other_check = radio_new (first_email, self);
		adw_entry_row_add_prefix (self->other_entry, GTK_WIDGET (self->other_check));
		adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->other_entry), _("Another address"));
	} else {
		adw_preferences_row_set_title (ADW_PREFERENCES_ROW (self->other_entry), _("Email"));
	}
	gtk_text_set_input_purpose (GTK_TEXT (gtk_editable_get_delegate (GTK_EDITABLE (self->other_entry))),
				    GTK_INPUT_PURPOSE_EMAIL);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (emails), GTK_WIDGET (self->other_entry));
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (emails));
	/* The first of them is chosen: the one to keep when there is one, and
	 * else GitHub's private address. With neither there is only the field. */
	if (first_email != NULL)
		gtk_check_button_set_active (first_email, TRUE);

	self->apply_button = gtk_button_new_with_mnemonic (_("_Apply"));
	gtk_widget_add_css_class (self->apply_button, "suggested-action");
	gtk_widget_add_css_class (self->apply_button, "pill");
	gtk_widget_add_css_class (cancel, "pill");
	gtk_widget_set_halign (buttons, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (buttons), cancel);
	gtk_box_append (GTK_BOX (buttons), self->apply_button);
	adw_preferences_group_add (ADW_PREFERENCES_GROUP (buttons_group), buttons);
	adw_preferences_page_add (ADW_PREFERENCES_PAGE (page), ADW_PREFERENCES_GROUP (buttons_group));

	g_signal_connect_swapped (self->name_entry, "changed", G_CALLBACK (name_typed_cb), self);
	g_signal_connect_swapped (self->other_entry, "changed", G_CALLBACK (other_typed_cb), self);
	g_signal_connect_swapped (self->name_entry, "entry-activated", G_CALLBACK (apply_cb), self);
	g_signal_connect_swapped (self->other_entry, "entry-activated", G_CALLBACK (apply_cb), self);
	g_signal_connect_swapped (self->apply_button, "clicked", G_CALLBACK (apply_cb), self);
	g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (cancel_cb), self);

	adw_bin_set_child (ADW_BIN (self), page);
	update_apply (self);
}

static void
ga_identity_page_dispose (GObject *object)
{
	GaIdentityPage *self = GA_IDENTITY_PAGE (object);

	g_clear_object (&self->session);
	G_OBJECT_CLASS (ga_identity_page_parent_class)->dispose (object);
}

static void
ga_identity_page_finalize (GObject *object)
{
	GaIdentityPage *self = GA_IDENTITY_PAGE (object);

	g_ptr_array_unref (self->offer_checks);
	g_ptr_array_unref (self->offer_emails);
	ga_identity_offer_free (self->offer);
	g_free (self->kept_name);
	g_free (self->kept_email);
	G_OBJECT_CLASS (ga_identity_page_parent_class)->finalize (object);
}

static void
ga_identity_page_class_init (GaIdentityPageClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = ga_identity_page_dispose;
	object_class->finalize = ga_identity_page_finalize;
}

static void
ga_identity_page_init (GaIdentityPage *self)
{
	self->offer_checks = g_ptr_array_new ();
	self->offer_emails = g_ptr_array_new ();
}

GtkWidget *
ga_identity_page_new (GaSession *session)
{
	GaIdentityPage *self;

	g_return_val_if_fail (GA_IS_SESSION (session), NULL);

	self = g_object_new (GA_TYPE_IDENTITY_PAGE, NULL);
	self->session = g_object_ref (session);
	build (self);
	return GTK_WIDGET (self);
}
