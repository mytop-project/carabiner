#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Saved display layouts per set of connected outputs, after KWin's
// OutputConfigurationStore (kwin/src/outputconfigurationstore.cpp). Pure data:
// no wlroots, no files; the compositor feeds it descriptions of the outputs it
// sees and asks what to apply. The text form is stored by the compositor only.

#define SETUPS_MAX_OUTPUTS 16
#define SETUPS_MAX_SETUPS 64
#define SETUPS_MAX_MODES 128
#define SETUPS_ID_LEN 96

struct setup_mode {
    int32_t width, height, refresh;   // refresh in millihertz
    bool preferred;
};

// What the compositor knows about a connected output.
struct setup_output {
    char id[SETUPS_ID_LEN];           // EDID identity (make model serial) or the connector name
    bool internal, can_disable;
    int width_mm, height_mm;
    bool laptop_lid;                  // the machine has a lid switch (for the internal panel scale)
    size_t mode_count;
    struct setup_mode modes[SETUPS_MAX_MODES];
};

// What to apply to one output.
struct setup_state {
    bool enabled;
    int x, y;
    int32_t width, height, refresh;
    double scale;
    int transform;
    uint32_t vrr;
    int priority;
};

enum setup_source { SETUP_NONE = 0, SETUP_SAVED, SETUP_GENERATED };

struct setup_store;

struct setup_store *setup_store_create(void);
void setup_store_destroy(struct setup_store *store);
bool setup_store_parse(struct setup_store *store, const char *text);
// Returns a malloc'd text form, or NULL.
char *setup_store_serialize(const struct setup_store *store);

// Remembers the state of every output as the layout for this set of outputs.
void setup_store_remember(struct setup_store *store, const struct setup_output *outputs,
    const struct setup_state *states, size_t count, bool lid_closed);

// Fills `states` for every output. A saved setup for exactly this set wins; otherwise one
// is generated from the closest saved setup and the rules below.
enum setup_source setup_store_query(const struct setup_store *store, const struct setup_output *outputs,
    size_t count, bool lid_closed, struct setup_state *states);

// KWin's rules, exposed for tests and for the Display page's "reset to default".
size_t setup_choose_mode(const struct setup_output *output);
double setup_choose_scale(const struct setup_output *output, int mode_width, int mode_height);

// Identity of identical monitors (tracker #1040, item 03; KWin's OutputConfigurationStore): an EDID identity that two
// connected outputs share gets "@CONNECTOR" appended, so each keeps a layout of its own. `connectors[i]` names
// outputs[i]'s connector. Unique EDID identities stay as they are, so saved setups keep matching; an identity that is
// already the connector name (no EDID) is left alone.
void setup_disambiguate(struct setup_output *outputs, const char *const *connectors, size_t count);

// The restore ladder: attempt 0 is the saved layout as it is; attempt 1 keeps the mode each output has now and applies
// the rest (position, scale, transform, enable, priority). False when `attempt` has no further step.
bool setup_restore_fallback(struct setup_state *wanted, const struct setup_state *current, size_t count, int attempt);
