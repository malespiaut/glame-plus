/* GLAME starts with an open project or says why it cannot.
 *
 * Each test starts the application with the swapfile as the test before it
 * left it, so they need their order. */

#include <glib/gstdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include "clipboard.h"
#include "glame_swapfile_page.h"
#include "glame_window.h"
#include "gpsm.h"
#include "swapfile.h"
#include "ui_test.h"

static char *home_path(const char *name)
{
	return g_build_filename(g_get_home_dir(), name, NULL);
}

static GlameSwapfilePage *get_page(GtkWindow *window)
{
	return GLAME_SWAPFILE_PAGE(gtk_widget_get_template_child(
		GTK_WIDGET(window), GLAME_TYPE_WINDOW, "swapfile_page"));
}

static gboolean is_done(gpointer page)
{
	return glame_swapfile_page_state(page) != GLAME_SWAPFILE_OPENING;
}

static void expect_state(GtkWindow *window, glame_swapfile_state_t state)
{
	ui_wait_until(is_done, get_page(window));
	g_assert_cmpint(glame_swapfile_page_state(get_page(window)), ==,
			state);
}

/* Activates an action that uses the swapfile. It must not wait for it. */
static void activate(GtkWindow *window, const char *action)
{
	GlameSwapfilePage *page = get_page(window);

	g_assert_true(gtk_widget_activate_action(GTK_WIDGET(page), action,
						 NULL));
	g_assert_cmpint(glame_swapfile_page_state(page), ==,
			GLAME_SWAPFILE_OPENING);
}

static void expect_file(const char *name, const char *contents)
{
	char *path = home_path(name);
	char *found;

	g_assert_true(g_file_get_contents(path, &found, NULL, NULL));
	g_assert_cmpstr(found, ==, contents);
	g_free(found);
	g_free(path);
}

static void write_file(const char *name, const char *contents)
{
	char *path = home_path(name);

	g_assert_true(g_file_set_contents(path, contents, -1, NULL));
	g_free(path);
}

/* The path in ~/.glamerc must be this one in the home directory. */
static void expect_saved(const char *name)
{
	char *path = home_path(name);
	char *config = home_path(".glamerc");
	char *found;

	g_assert_true(g_file_get_contents(config, &found, NULL, NULL));
	g_assert_nonnull(strstr(found, path));
	g_free(found);
	g_free(config);
	g_free(path);
}

static void expect_project(void)
{
	gpsm_item_t *project;

	g_assert_nonnull(gpsm_root());
	g_assert_cmpint(gpsm_grp_nritems(gpsm_root()), ==, 1);
	project = gpsm_grp_first(gpsm_root());
	g_assert_cmpstr(gpsm_item_label(project), ==, "project");
	g_assert_cmpint(gpsm_grp_nritems(project), ==, 1);
	g_assert_cmpstr(gpsm_item_label(gpsm_grp_first(project)), ==, "track");
}


static void test_first_run(GtkWindow *window)
{
	char *config = home_path(".glamerc");
	SAMPLE samples[100] = { 0 };
	gpsm_grp_t *project;
	gpsm_swfile_t *swfile;
	swfd_t fd;

	expect_state(window, GLAME_SWAPFILE_WELCOME);
	ui_save_png(window, "swapfile-welcome.png");
	g_assert_false(g_file_test(config, G_FILE_TEST_EXISTS));

	activate(window, "swapfile.create");
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_saved(".glameswap");
	ui_save_png(window, "swapfile-open.png");

	project = gpsm_newgrp("project");
	swfile = gpsm_newswfile("track");
	gpsm_item_place(project, (gpsm_item_t *)swfile, 0, 0);
	gpsm_item_place(gpsm_root(), (gpsm_item_t *)project, 0, 0);

	/* Quitting must delete this copy. */
	fd = sw_open(gpsm_swfile_filename(swfile), O_RDWR);
	g_assert_cmpint(sw_write(fd, samples, sizeof(samples)), ==,
			sizeof(samples));
	sw_close(fd);
	gpsm_invalidate_swapfile(gpsm_swfile_filename(swfile));
	g_assert_cmpint(clipboard_copy((gpsm_item_t *)project, 0,
				       G_N_ELEMENTS(samples)), ==, 0);
	g_free(config);
}

static void test_restart(GtkWindow *window)
{
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_project();
	/* A new process would show what is left as unrecognized tracks. This one
	 * still knows them. */
	g_assert_true(clipboard_is_empty());
}

static void rename_in_home(const char *from, const char *to)
{
	char *from_path = home_path(from);
	char *to_path = home_path(to);

	g_assert_cmpint(g_rename(from_path, to_path), ==, 0);
	g_free(from_path);
	g_free(to_path);
}

static void move_away(void)
{
	g_assert_null(gpsm_root());
	rename_in_home(".glameswap", "moved");
}

static void test_missing(GtkWindow *window)
{
	expect_state(window, GLAME_SWAPFILE_MISSING);
	ui_save_png(window, "swapfile-missing.png");

	rename_in_home("moved", ".glameswap");
	activate(window, "swapfile.retry");
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_project();
}

static void write_lock(pid_t pid)
{
	char *text = g_strdup_printf("%i\n", (int)pid);

	write_file(".glameswap/.lock", text);
	g_free(text);
}

static void lock_by_other(void)
{
	write_lock(getppid());
}

static void test_in_use(GtkWindow *window)
{
	char *lock = home_path(".glameswap/.lock");

	expect_state(window, GLAME_SWAPFILE_IN_USE);
	ui_save_png(window, "swapfile-in-use.png");

	g_assert_cmpint(g_unlink(lock), ==, 0);
	activate(window, "swapfile.retry");
	g_free(lock);
	/* Now the window closes while the swapfile opens. */
}

static void lock_by_crashed(void)
{
	pid_t pid = fork();

	/* A process that no longer exists. */
	if (pid == 0) {
		_exit(0);
	}
	waitpid(pid, NULL, 0);
	write_lock(pid);
}

static void test_damaged(GtkWindow *window)
{
	char *lock = home_path(".glameswap/.lock");
	char *before;

	g_assert_true(g_file_get_contents(lock, &before, NULL, NULL));
	expect_state(window, GLAME_SWAPFILE_DAMAGED);
	ui_save_png(window, "swapfile-damaged.png");
	expect_file(".glameswap/.lock", before);
	g_assert_null(gpsm_root());

	activate(window, "swapfile.repair");
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_project();
	g_free(before);
	g_free(lock);
}

/* The file of the project tree becomes unreadable while GLAME runs. */
static void end_by_error(void)
{
	char *swapfile = home_path(".glameswap");
	char *tree = home_path(".glameswap/0");
	int status;
	pid_t pid = fork();

	if (pid == 0) {
		struct rlimit no_core = { 0, 0 };

		setrlimit(RLIMIT_CORE, &no_core);
		if (swapfile_open(swapfile, 0) == 0) {
			g_chmod(tree, 0);
			sw_open(0, O_RDWR);
		}
		_exit(0);
	}
	waitpid(pid, &status, 0);
	g_assert_cmpint(status, !=, 0);
	g_assert_cmpint(g_chmod(tree, 0600), ==, 0);
	g_free(tree);
	g_free(swapfile);
}

static void test_ended_by_error(GtkWindow *window)
{
	AdwStatusPage *status_page = ADW_STATUS_PAGE(
		gtk_widget_get_template_child(GTK_WIDGET(get_page(window)),
			GLAME_TYPE_SWAPFILE_PAGE, "status_page"));

	expect_state(window, GLAME_SWAPFILE_DAMAGED);
	ui_save_png(window, "swapfile-ended-by-error.png");
	g_assert_true(g_str_has_suffix(
		adw_status_page_get_description(status_page),
		"\nCannot read file metadata (Permission denied)"));

	activate(window, "swapfile.repair");
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_project();
}

static void set_mode(int mode)
{
	char *path = home_path(".glameswap");

	g_assert_cmpint(g_chmod(path, mode), ==, 0);
	g_free(path);
}

static void forbid(void)
{
	set_mode(0);
}

/* The file of the project tree, inside the swapfile. */
static void forbid_file(void)
{
	char *path = home_path(".glameswap/0");

	g_assert_cmpint(g_chmod(path, 0), ==, 0);
	g_free(path);
}

static void forbid_references(void)
{
	g_assert_cmpint(system("chmod a-w $HOME/.glameswap/clusters.meta/*/*"),
			==, 0);
}

static void test_no_permission(GtkWindow *window)
{
	expect_state(window, GLAME_SWAPFILE_NO_PERMISSION);
	ui_save_png(window, "swapfile-no-permission.png");

	set_mode(0700);
	g_assert_cmpint(system("chmod -R u+rw $HOME/.glameswap"), ==, 0);
	activate(window, "swapfile.retry");
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_project();
}

/* GLAME finds something at the place that the user chose. */
static void test_existing(GtkWindow *window)
{
	GlameSwapfilePage *page = get_page(window);
	char *folder = home_path("folder");
	char *copy = home_path("copy");

	expect_state(window, GLAME_SWAPFILE_MISSING);
	g_assert_cmpint(g_mkdir(folder, 0700), ==, 0);
	write_file("folder/.glameswap", "precious");

	g_assert_true(gtk_widget_activate_action(GTK_WIDGET(page),
						 "swapfile.choose", NULL));
	expect_state(window, GLAME_SWAPFILE_CHOOSE);
	glame_swapfile_page_select(page, folder);
	ui_save_png(window, "swapfile-choose.png");
	activate(window, "swapfile.create");
	expect_state(window, GLAME_SWAPFILE_NOT_ONE);
	ui_save_png(window, "swapfile-not-one.png");
	expect_file("folder/.glameswap", "precious");
	expect_saved(".glameswap");

	/* A swapfile is opened, not replaced. */
	rename_in_home("moved", "copy");
	glame_swapfile_page_select(page, copy);
	activate(window, "swapfile.create");
	expect_state(window, GLAME_SWAPFILE_OPEN);
	expect_project();
	expect_saved("copy");
	g_free(copy);
	g_free(folder);
}

static void add_start(const char *path, void (*prepare)(void),
		      void (*body)(GtkWindow *window))
{
	char *prepare_path = g_strconcat(path, "-prepare", NULL);

	g_test_add_func(prepare_path, prepare);
	ui_add_test(path, body);
	g_free(prepare_path);
}

void add_tests(void)
{
	ui_add_test("/swapfile/first-run", test_first_run);
	ui_add_test("/swapfile/restart", test_restart);
	add_start("/swapfile/missing", move_away, test_missing);
	add_start("/swapfile/in-use", lock_by_other, test_in_use);
	ui_add_test("/swapfile/closed-while-opening", test_restart);
	add_start("/swapfile/damaged", lock_by_crashed, test_damaged);
	add_start("/swapfile/ended-by-error", end_by_error,
		  test_ended_by_error);
	add_start("/swapfile/no-permission", forbid, test_no_permission);
	add_start("/swapfile/unreadable-file", forbid_file,
		  test_no_permission);
	add_start("/swapfile/read-only-references", forbid_references,
		  test_no_permission);
	add_start("/swapfile/existing", move_away, test_existing);
}
