/* SPDX-License-Identifier: MIT */

#include "config.h"

#include "ga-sign-in-dialog.h"

#include <glib/gi18n.h>

#include "ga-identity-page.h"

struct _GaSignInDialog {
	AdwDialog parent_instance;

	GaSession	*session;
	gboolean	 choosing;	/* the identity page is the session's present choice */

	AdwBanner	*banner;
	AdwToastOverlay	*toasts;
	GtkStack	*stack;
	GtkLabel	*busy_label;
	GtkLabel	*code_label;
	GtkWidget	*open_button;
	AdwBin		*identity_bin;
};

G_DEFINE_FINAL_TYPE (GaSignInDialog, ga_sign_in_dialog, ADW_TYPE_DIALOG)

gboolean
ga_sign_in_dialog_wanted (GaSession *session)
{
	GaState state = ga_session_get_state (session);

	return state == GA_STATE_SIGNING_IN || state == GA_STATE_SETTING_UP || state == GA_STATE_CHOOSING_IDENTITY;
}

static void
copy_code (GaSignInDialog *self)
{
	const char *code = ga_session_get_code (self->session);

	if (code == NULL)
		return;
	gdk_clipboard_set_text (gtk_widget_get_clipboard (GTK_WIDGET (self)), code);
	adw_toast_overlay_add_toast (self->toasts, adw_toast_new (_("Code copied")));
}

static void
copy_and_open_cb (GaSignInDialog *self)
{
	const char *uri = ga_session_get_uri (self->session);
	GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (self));
	g_autoptr(GtkUriLauncher) launcher = NULL;

	copy_code (self);
	if (uri == NULL)
		return;
	launcher = gtk_uri_launcher_new (uri);
	gtk_uri_launcher_launch (launcher, GTK_IS_WINDOW (root) ? GTK_WINDOW (root) : NULL, NULL, NULL, NULL);
}

/* Whether the page was another one. */
static gboolean
set_page (GaSignInDialog *self,
	  const char *page)
{
	if (g_strcmp0 (gtk_stack_get_visible_child_name (self->stack), page) == 0)
		return FALSE;
	gtk_stack_set_visible_child_name (self->stack, page);
	/* The focus goes with it: left behind, it is on a button of a page that
	 * is no longer shown, and Enter presses that. */
	gtk_widget_child_focus (gtk_stack_get_visible_child (self->stack), GTK_DIR_TAB_FORWARD);
	return TRUE;
}

static gboolean
show_page (GaSignInDialog *self,
	   const char *page,
	   const char *title,
	   int height)
{
	gboolean changed = set_page (self, page);

	adw_dialog_set_title (ADW_DIALOG (self), title);
	adw_dialog_set_content_height (ADW_DIALOG (self), height);
	return changed;
}

static void
update (GaSignInDialog *self)
{
	const GError *error = ga_session_get_error (self->session);
	GaState state = ga_session_get_state (self->session);

	/* What ends the sign-in is said by the window, under the dialog as it
	 * closes. This is for what leaves the choice open, such as a name
	 * that git does not take. */
	if (error != NULL)
		adw_banner_set_title (self->banner, error->message);
	adw_banner_set_revealed (self->banner, error != NULL && state == GA_STATE_CHOOSING_IDENTITY);

	if (state != GA_STATE_CHOOSING_IDENTITY && state != GA_STATE_SETTING_UP)
		self->choosing = FALSE;

	switch (state) {
	case GA_STATE_SIGNING_IN:
		if (ga_session_get_code (self->session) != NULL) {
			gtk_label_set_label (self->code_label, ga_session_get_code (self->session));
			/* Enter does the next thing; the code is not left selected.
			 * Once, as the code appears: the focus is the person's after. */
			if (show_page (self, "code", _("Sign In to GitHub"), 420))
				gtk_widget_grab_focus (self->open_button);
		} else {
			gtk_label_set_label (self->busy_label, _("Contacting GitHub…"));
			show_page (self, "busy", _("Sign In to GitHub"), 420);
		}
		break;
	case GA_STATE_SETTING_UP:
		gtk_label_set_label (self->busy_label, _("Setting up git…"));
		/* The size stays as it is: this comes between two pages. So does
		 * the title, unless the dialog opens here and has none. */
		set_page (self, "busy");
		if (*adw_dialog_get_title (ADW_DIALOG (self)) == '\0')
			adw_dialog_set_title (ADW_DIALOG (self), _("Setting Up"));
		break;
	case GA_STATE_CHOOSING_IDENTITY:
		/* Made once for each choice, so that what the person typed stays
		 * when git refuses a value. */
		if (!self->choosing) {
			adw_bin_set_child (self->identity_bin, ga_identity_page_new (self->session));
			self->choosing = TRUE;
		}
		show_page (self, "identity", _("Name and Email"), 640);
		break;
	default:
		/* Whoever presented the dialog closes it now. */
		break;
	}
}

static GtkWidget *
pill_button (const char *label,
	     gboolean suggested)
{
	GtkWidget *button = gtk_button_new_with_mnemonic (label);

	gtk_widget_add_css_class (button, "pill");
	if (suggested)
		gtk_widget_add_css_class (button, "suggested-action");
	gtk_widget_set_halign (button, GTK_ALIGN_CENTER);
	return button;
}

static GtkWidget *
build_busy (GaSignInDialog *self)
{
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 18);
	GtkWidget *spinner = adw_spinner_new ();
	GtkWidget *cancel = pill_button (_("_Cancel"), FALSE);

	gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
	gtk_widget_set_size_request (spinner, 48, 48);
	gtk_widget_set_halign (spinner, GTK_ALIGN_CENTER);
	self->busy_label = GTK_LABEL (gtk_label_new (NULL));
	gtk_widget_add_css_class (GTK_WIDGET (self->busy_label), "dim-label");
	g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (adw_dialog_close), self);
	gtk_box_append (GTK_BOX (box), spinner);
	gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->busy_label));
	gtk_box_append (GTK_BOX (box), cancel);
	return box;
}

static GtkWidget *
build_code (GaSignInDialog *self)
{
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 18);
	GtkWidget *code_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *copy = gtk_button_new_from_icon_name ("edit-copy-symbolic");
	GtkWidget *text = gtk_label_new (_("Enter this code on github.com to let this computer use your account."));
	GtkWidget *open = pill_button (_("Copy Code and _Open GitHub"), TRUE);
	GtkWidget *cancel = pill_button (_("_Cancel"), FALSE);

	gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
	gtk_widget_set_margin_start (box, 24);
	gtk_widget_set_margin_end (box, 24);
	gtk_widget_set_margin_top (box, 12);
	gtk_widget_set_margin_bottom (box, 24);

	self->code_label = GTK_LABEL (gtk_label_new (NULL));
	gtk_label_set_selectable (self->code_label, TRUE);
	gtk_widget_add_css_class (GTK_WIDGET (self->code_label), "ga-code");
	gtk_widget_set_tooltip_text (copy, _("Copy Code"));
	gtk_widget_add_css_class (copy, "flat");
	gtk_widget_set_valign (copy, GTK_ALIGN_CENTER);
	gtk_widget_set_halign (code_box, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (code_box), GTK_WIDGET (self->code_label));
	gtk_box_append (GTK_BOX (code_box), copy);

	gtk_label_set_wrap (GTK_LABEL (text), TRUE);
	gtk_label_set_justify (GTK_LABEL (text), GTK_JUSTIFY_CENTER);
	gtk_label_set_max_width_chars (GTK_LABEL (text), 40);
	gtk_widget_add_css_class (text, "dim-label");

	g_signal_connect_swapped (copy, "clicked", G_CALLBACK (copy_code), self);
	g_signal_connect_swapped (open, "clicked", G_CALLBACK (copy_and_open_cb), self);
	g_signal_connect_swapped (cancel, "clicked", G_CALLBACK (adw_dialog_close), self);

	gtk_box_append (GTK_BOX (box), code_box);
	gtk_box_append (GTK_BOX (box), text);
	gtk_box_append (GTK_BOX (box), open);
	gtk_box_append (GTK_BOX (box), cancel);
	self->open_button = open;
	return box;
}

static void
ga_sign_in_dialog_dispose (GObject *object)
{
	GaSignInDialog *self = GA_SIGN_IN_DIALOG (object);

	g_clear_object (&self->session);
	G_OBJECT_CLASS (ga_sign_in_dialog_parent_class)->dispose (object);
}

static void
ga_sign_in_dialog_class_init (GaSignInDialogClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = ga_sign_in_dialog_dispose;
}

static void
ga_sign_in_dialog_init (GaSignInDialog *self)
{
}

AdwDialog *
ga_sign_in_dialog_new (GaSession *session)
{
	GaSignInDialog *self;
	GtkWidget *view = adw_toolbar_view_new ();

	g_return_val_if_fail (GA_IS_SESSION (session), NULL);

	self = g_object_new (GA_TYPE_SIGN_IN_DIALOG,
			     "content-width", 460,
			     "content-height", 420,
			     NULL);
	self->session = g_object_ref (session);

	self->banner = ADW_BANNER (adw_banner_new (""));
	/* The words can be git's or gh's own: they are not markup. */
	adw_banner_set_use_markup (self->banner, FALSE);

	self->stack = GTK_STACK (gtk_stack_new ());
	gtk_stack_add_named (self->stack, build_busy (self), "busy");
	gtk_stack_add_named (self->stack, build_code (self), "code");
	self->identity_bin = ADW_BIN (adw_bin_new ());
	gtk_stack_add_named (self->stack, GTK_WIDGET (self->identity_bin), "identity");

	self->toasts = ADW_TOAST_OVERLAY (adw_toast_overlay_new ());
	adw_toast_overlay_set_child (self->toasts, GTK_WIDGET (self->stack));
	adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), adw_header_bar_new ());
	adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), GTK_WIDGET (self->banner));
	adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (view), GTK_WIDGET (self->toasts));
	adw_dialog_set_child (ADW_DIALOG (self), view);

	g_signal_connect_object (session, "changed", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
	update (self);
	return ADW_DIALOG (self);
}
