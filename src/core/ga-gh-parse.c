/* SPDX-License-Identifier: MIT */

#include "ga-gh-parse.h"

#include <glib/gi18n.h>
#include <json-glib/json-glib.h>

#include "ga-error.h"

/* Without the colour and style sequences of a terminal: ESC [ ... letter. */
static char *
strip_escapes (const char *text)
{
	GString *plain = g_string_new (NULL);

	for (const char *p = text; *p != '\0'; p++) {
		if (*p == '\033' && p[1] == '[') {
			p += 2;
			while (*p != '\0' && !(*p >= '@' && *p <= '~'))
				p++;
			if (*p == '\0')
				break;
			continue;
		}
		g_string_append_c (plain, *p);
	}
	return g_string_free (plain, FALSE);
}

static gboolean
is_code (const char *word,
	 gsize length)
{
	if (length != 9 || word[4] != '-')
		return FALSE;
	for (gsize i = 0; i < length; i++)
		if (i != 4 && !g_ascii_isalnum (word[i]))
			return FALSE;
	return TRUE;
}

static gboolean
is_separator (char c,
	      gboolean in_address)
{
	if (g_ascii_isspace (c))
		return TRUE;
	return !in_address && (c == ':' || c == ',' || c == ';');
}

/* Calls take () for each word that is whole: one that is followed by a
 * separator. The last word of the text may still be arriving. */
static char *
find_word (const char *text,
	   gboolean in_address,
	   gboolean (*take) (const char *word, gsize length))
{
	const char *p = text;

	while (*p != '\0') {
		const char *start;
		gsize length;

		while (*p != '\0' && is_separator (*p, in_address))
			p++;
		start = p;
		while (*p != '\0' && !is_separator (*p, in_address))
			p++;
		if (*p == '\0')
			break;
		length = (gsize) (p - start);
		/* The punctuation of a sentence is not part of the word. */
		while (length > 0 && strchr (".,;:)]'\"", start[length - 1]) != NULL)
			length--;
		while (length > 0 && strchr ("([`'\"", start[0]) != NULL) {
			start++;
			length--;
		}
		if (take (start, length))
			return g_strndup (start, length);
	}
	return NULL;
}

static gboolean
is_address (const char *word,
	    gsize length)
{
	gsize prefix = strlen (GA_GH_DEVICE_URI);

	if (length < prefix || strncmp (word, GA_GH_DEVICE_URI, prefix) != 0)
		return FALSE;
	/* Not https://github.com/login/devices-of-another-kind. */
	return length == prefix || strchr ("?#/", word[prefix]) != NULL;
}

gboolean
ga_gh_parse_login (const char *text,
		   char **code,
		   char **uri)
{
	g_autofree char *plain = NULL;
	g_autofree char *found = NULL;

	*code = NULL;
	*uri = NULL;
	if (text == NULL)
		return FALSE;
	plain = strip_escapes (text);
	found = find_word (plain, FALSE, is_code);
	if (found == NULL)
		return FALSE;
	*code = g_steal_pointer (&found);
	*uri = find_word (plain, TRUE, is_address);
	if (*uri == NULL)
		*uri = g_strdup (GA_GH_DEVICE_URI);
	return TRUE;
}

static JsonObject *
parse_object (JsonParser *parser,
	      const char *json,
	      GError **error)
{
	g_autoptr(GError) local = NULL;
	JsonNode *root;

	if (json == NULL || !json_parser_load_from_data (parser, json, -1, &local) ||
	    (root = json_parser_get_root (parser)) == NULL || !JSON_NODE_HOLDS_OBJECT (root)) {
		g_set_error_literal (error, GA_ERROR, GA_ERROR_PARSE, _("GitHub CLI answered with something unexpected."));
		return NULL;
	}
	return json_node_get_object (root);
}

/* A member that is text and not empty, or NULL. */
static const char *
get_text (JsonObject *object,
	  const char *member)
{
	JsonNode *node = json_object_get_member (object, member);
	const char *text;

	if (node == NULL || !JSON_NODE_HOLDS_VALUE (node) || json_node_get_value_type (node) != G_TYPE_STRING)
		return NULL;
	text = json_node_get_string (node);
	return text != NULL && *text != '\0' ? text : NULL;
}

/* gh has one state for a token that GitHub refused and for a GitHub that it
 * did not reach, and tells them apart only in its words, which have the
 * status of GitHub's answer. */
static gboolean
says_rejected (const char *error)
{
	return error != NULL && (strstr (error, "401 Unauthorized") != NULL || strstr (error, "HTTP 401") != NULL);
}

static GaAccount *
account_from (JsonObject *entry)
{
	GaAccount *account = g_new0 (GaAccount, 1);
	const char *scopes = get_text (entry, "scopes");
	g_autoptr(GStrvBuilder) builder = g_strv_builder_new ();

	account->login = g_strdup (get_text (entry, "login"));
	account->valid = g_strcmp0 (get_text (entry, "state"), "success") == 0;
	account->rejected = !account->valid && says_rejected (get_text (entry, "error"));
	account->token_source = g_strdup (get_text (entry, "tokenSource"));
	account->in_keyring = g_strcmp0 (account->token_source, "keyring") == 0;
	if (scopes != NULL) {
		g_auto(GStrv) parts = g_strsplit (scopes, ",", -1);

		for (gsize i = 0; parts[i] != NULL; i++) {
			g_strstrip (parts[i]);
			if (*parts[i] != '\0')
				g_strv_builder_add (builder, parts[i]);
		}
	}
	account->scopes = g_strv_builder_end (builder);
	return account;
}

static gboolean
is_true (JsonObject *object,
	 const char *member)
{
	JsonNode *node = json_object_get_member (object, member);

	return node != NULL && JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_BOOLEAN &&
	       json_node_get_boolean (node);
}

GPtrArray *
ga_gh_parse_accounts (const char *json,
		      GError **error)
{
	g_autoptr(JsonParser) parser = json_parser_new ();
	g_autoptr(GPtrArray) accounts = g_ptr_array_new_with_free_func ((GDestroyNotify) ga_account_free);
	JsonObject *root;
	JsonNode *node;
	JsonArray *entries;

	root = parse_object (parser, json, error);
	if (root == NULL)
		return NULL;
	node = json_object_get_member (root, "hosts");
	if (node == NULL || !JSON_NODE_HOLDS_OBJECT (node)) {
		g_set_error_literal (error, GA_ERROR, GA_ERROR_PARSE, _("GitHub CLI answered with something unexpected."));
		return NULL;
	}
	node = json_object_get_member (json_node_get_object (node), GA_GH_HOST);
	if (node == NULL)
		return g_steal_pointer (&accounts);
	if (!JSON_NODE_HOLDS_ARRAY (node)) {
		g_set_error_literal (error, GA_ERROR, GA_ERROR_PARSE, _("GitHub CLI answered with something unexpected."));
		return NULL;
	}
	entries = json_node_get_array (node);
	for (guint i = 0; i < json_array_get_length (entries); i++) {
		JsonNode *element = json_array_get_element (entries, i);
		JsonObject *entry;
		GaAccount *account;

		if (!JSON_NODE_HOLDS_OBJECT (element))
			continue;
		entry = json_node_get_object (element);
		if (get_text (entry, "login") == NULL)
			continue;
		account = account_from (entry);
		account->active = is_true (entry, "active");
		g_ptr_array_add (accounts, account);
	}
	return g_steal_pointer (&accounts);
}

GaAccount *
ga_gh_parse_status (const char *json,
		    gboolean *found,
		    GError **error)
{
	g_autoptr(GPtrArray) accounts = ga_gh_parse_accounts (json, error);
	const GaAccount *chosen;

	*found = FALSE;
	if (accounts == NULL)
		return NULL;
	chosen = ga_accounts_get_active (accounts);
	*found = chosen != NULL;
	return ga_account_copy (chosen);
}

GaUser *
ga_gh_parse_user (const char *json,
		  GError **error)
{
	g_autoptr(JsonParser) parser = json_parser_new ();
	JsonObject *root = parse_object (parser, json, error);
	JsonNode *id;
	GaUser *user;

	if (root == NULL)
		return NULL;
	id = json_object_get_member (root, "id");
	if (get_text (root, "login") == NULL || id == NULL || !JSON_NODE_HOLDS_VALUE (id) ||
	    json_node_get_value_type (id) != G_TYPE_INT64 || json_node_get_int (id) <= 0) {
		g_set_error_literal (error, GA_ERROR, GA_ERROR_PARSE, _("GitHub did not say whose account this is."));
		return NULL;
	}
	user = g_new0 (GaUser, 1);
	user->id = json_node_get_int (id);
	user->login = g_strdup (get_text (root, "login"));
	user->name = g_strdup (get_text (root, "name"));
	user->email = g_strdup (get_text (root, "email"));
	return user;
}

char *
ga_gh_parse_primary_email (const char *json)
{
	g_autoptr(JsonParser) parser = json_parser_new ();
	JsonNode *root;
	JsonArray *entries;

	if (json == NULL || !json_parser_load_from_data (parser, json, -1, NULL) ||
	    (root = json_parser_get_root (parser)) == NULL || !JSON_NODE_HOLDS_ARRAY (root))
		return NULL;
	entries = json_node_get_array (root);
	for (guint i = 0; i < json_array_get_length (entries); i++) {
		JsonNode *element = json_array_get_element (entries, i);
		JsonObject *entry;

		if (!JSON_NODE_HOLDS_OBJECT (element))
			continue;
		entry = json_node_get_object (element);
		if (is_true (entry, "primary") && is_true (entry, "verified"))
			return g_strdup (get_text (entry, "email"));
	}
	return NULL;
}

char *
ga_gh_avatar_uri (const char *login)
{
	gsize length;

	if (login == NULL)
		return NULL;
	length = strlen (login);
	if (length == 0 || length > 39)
		return NULL;
	for (gsize i = 0; i < length; i++)
		if (!g_ascii_isalnum (login[i]) && login[i] != '-' && login[i] != '_')
			return NULL;
	return g_strdup_printf ("https://" GA_GH_HOST "/%s.png?size=160", login);
}
