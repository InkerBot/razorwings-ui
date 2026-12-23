/* Master and detail: the diagnostic dashboard this framework was extracted from, with made-up
 * data. Wide windows show list and details side by side, narrow ones one at a time. */
#include <razorwings/razorwings.h>

#include <stdio.h>
#include <string.h>

/* ---- Model ---- */

typedef struct probe {
  const char *name, *channel, *summary, *detail, *mechanism;
  rw_tone tone;
} probe;

static probe probes[] = {
    {"debugger", "A | T0", "Tracer attached to this process", "TracerPid=0, no debugger",
     "Reads the tracer field of the process status and compares it with a second, independent "
     "query. A mismatch between both means that one of them has been hooked.",
     RW_TONE_SUCCESS},
    {"hooks", "B | T1", "Inline hooks in system functions", "2 of 64 prologues modified",
     "Compares the first bytes of frequently hooked functions with the copy on disk: "
     "/usr/lib/x86_64-linux-gnu/libc.so.6",
     RW_TONE_DANGER},
    {"modules", "B | T1", "Unexpected libraries", "1 unknown module: libtrace.so",
     "Walks the list of loaded modules and reports everything that is neither part of the system "
     "nor signed by the vendor.",
     RW_TONE_WARNING},
    {"integrity", "C | T2", "Checksum of the code segment", "crc=0x8f31c2d0, sealed",
     "Hashes the code segment and compares it with the value sealed after linking.",
     RW_TONE_SUCCESS},
    {"timing", "A | T0", "Single-stepping by time", "312 ns, limit 5000 ns",
     "Measures a short sequence of instructions. Stepping through it takes far longer.",
     RW_TONE_SUCCESS},
    {"emulator", "C | T1", "Virtual hardware", "not sampled",
     "Looks for device names and drivers that only exist in virtual machines.", RW_TONE_NEUTRAL},
};
enum { PROBES = sizeof(probes) / sizeof(probes[0]) };

typedef struct inspector {
  int tab;
  int selected; /* -1 = none */
  int scans;
  bool simulate;
} inspector;

static const char *label_of(rw_tone tone) {
  return tone == RW_TONE_SUCCESS   ? "CLEAN"
         : tone == RW_TONE_WARNING ? "INFO"
         : tone == RW_TONE_DANGER  ? "TRIGGERED"
                                   : "OPT-IN";
}

static bool is_alert(const probe *p) {
  return p->tone == RW_TONE_WARNING || p->tone == RW_TONE_DANGER;
}

static bool is_listed(const inspector *in, int i) { return in->tab == 0 || is_alert(&probes[i]); }

/* Next listed probe in the given direction, wrapping around. */
static void step(inspector *in, int delta) {
  for (int n = 0, i = in->selected; n < PROBES; ++n) {
    i = (i + delta + PROBES) % PROBES;
    if (is_listed(in, i)) {
      in->selected = i;
      return;
    }
  }
}

static void scan(rw_ui *ui, inspector *in) {
  ++in->scans;
  probes[0].tone = in->simulate ? RW_TONE_DANGER : RW_TONE_SUCCESS;
  probes[0].detail = in->simulate ? "TracerPid=4711 (simulated)" : "TracerPid=0, no debugger";
  rw_toast(ui, RW_TONE_SUCCESS, "Environment re-scanned");
}

/* ---- Components: ordinary functions ---- */

/* Card whose text is copied by clicking it. */
static void copy_card(rw_ui *ui, const char *title, const char *text, rw_tone tone) {
  rw_card_opts opts = {.tone = tone, .clickable = true};
  if (rw_card_begin_ex(ui, title, opts)) {
    rw_copy(ui, text);
    rw_toastf(ui, RW_TONE_SUCCESS, "Copied: %s", title);
  }
  rw_text_muted(ui, title);
  rw_text(ui, text);
  rw_card_end(ui);
}

static void header(rw_ui *ui, inspector *in) {
  int alerts = 0;
  for (int i = 0; i < PROBES; ++i)
    alerts += is_alert(&probes[i]);

  RW_ROW(ui) {
    rw_dot(ui, alerts ? RW_TONE_DANGER : RW_TONE_SUCCESS);
    rw_flex(ui, 1);
    rw_title(ui, alerts ? "ANOMALY DETECTED" : "ALL CLEAN");
    if (rw_avail_width(ui) > 0)
      rw_badge(ui, RW_TONE_ACCENT, "SNAPSHOT");
  }
  rw_textf(ui, "linux/x86_64 | pid=4242 | scan #%d", in->scans);
  RW_WRAP(ui) {
    if (rw_button_tone(ui, RW_TONE_ACCENT, "Re-scan") || rw_shortcut(ui, 0, 'R'))
      scan(ui, in);
    rw_tone tone = in->simulate ? RW_TONE_DANGER : RW_TONE_NEUTRAL;
    if (rw_button_tone(ui, tone, in->simulate ? "Simulate: ON###sim" : "Simulate: OFF###sim")) {
      in->simulate = !in->simulate;
      scan(ui, in);
    }
    if (rw_button(ui, "A-"))
      rw_zoom_by(ui, -1);
    if (rw_button(ui, "A+"))
      rw_zoom_by(ui, 1);
  }

  char alert_tab[32];
  (void)snprintf(alert_tab, sizeof(alert_tab), "Alerts (%d)###alerts", alerts);
  rw_tabs(ui, (const char *const[]){"All", alert_tab}, 2, &in->tab);
}

static void probe_list(rw_ui *ui, inspector *in) {
  rw_section(ui, "PROBES", "channel | tier");
  RW_GRID(ui, 340) {
    for (int i = 0; i < PROBES; ++i) {
      const probe *p = &probes[i];
      rw_card_opts opts = {.tone = p->tone, .clickable = true, .selected = in->selected == i};
      if (!is_listed(in, i))
        continue;
      if (rw_card_begin_ex(ui, p->name, opts))
        in->selected = in->selected == i ? -1 : i;
      RW_ROW(ui) {
        rw_text(ui, p->name);
        rw_text_muted(ui, p->channel);
        rw_spacer(ui);
        rw_badge(ui, p->tone, label_of(p->tone));
      }
      rw_text_muted(ui, p->summary);
      rw_text_line(ui, rw_get_theme(ui)->text_dim, p->detail);
      rw_card_end(ui);
    }
  }
}

static void probe_detail(rw_ui *ui, inspector *in, const probe *p, bool split) {
  RW_WRAP(ui) {
    bool close = rw_button_tone(ui, RW_TONE_ACCENT, split ? "Close" : "Back");
    if (rw_button(ui, "Prev") || rw_shortcut(ui, 0, '['))
      step(in, -1);
    if (rw_button(ui, "Next") || rw_shortcut(ui, 0, ']'))
      step(in, 1);
    if (close || rw_back_pressed(ui))
      in->selected = -1;
  }
  RW_SCROLL(ui, "detail") {
    RW_ROW(ui) {
      rw_flex(ui, 1);
      rw_title(ui, p->name);
      rw_badge(ui, p->tone, label_of(p->tone));
    }
    copy_card(ui, "RESULT", p->detail, p->tone);
    copy_card(ui, "DETECTION MECHANISM", p->mechanism, RW_TONE_NEUTRAL);
    copy_card(ui, "SUMMARY", p->summary, RW_TONE_NEUTRAL);
  }
}

/* ---- View ---- */

void inspector_view(rw_ui *ui, void *user);
void inspector_view(rw_ui *ui, void *user) {
  inspector *in = user;
  int shown = in->selected; /* stays the same while the lists below change the selection */
  bool detail = shown >= 0, split = detail && rw_avail_width(ui) >= 760;

  header(ui, in);
  rw_separator(ui);
  rw_flex(ui, 1); /* the rest of the window */
  RW_ROW(ui) {
    if (!detail || split) {
      rw_flex(ui, 52);
      RW_SCROLL(ui, "list") { probe_list(ui, in); }
    }
    if (split)
      rw_separator(ui);
    if (detail) {
      rw_flex(ui, 48);
      RW_COL(ui) { probe_detail(ui, in, &probes[shown], split); }
    }
  }
}

inspector inspector_state = {.selected = -1, .scans = 1};

#ifndef RW_NO_MAIN
static const rw_app app = {.title = "Inspector",
                           .width = 1040,
                           .height = 700,
                           .view = inspector_view,
                           .user = &inspector_state};
RW_MAIN(app)
#endif
