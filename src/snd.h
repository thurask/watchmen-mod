// snd.h - Watchmen Menu 0.2.0-preview6, misc group: the PURE decision of the sound quick toggles (s20/research_misc.md 10.3).
// No Windows or game calls; test_host/rs_test.cpp checks it on its own.
//
// Per category (music, effects, voice) the add-on keeps the factor it last sent to SoundCtrl. The game only ever writes 1.0 into
// these factors (GameStateCtrl's setters, after a settings reload and every frame while the audio options are open) [code], so:
//   * the wanted factor changed (box, slider, hotkey, Switch everything off) -> send it once;
//   * the wanted factor is not 1 but the live one differs by > 0.001 for >= 1 s, and the last send is >= 3 s ago -> send again
//     ("the game reset the level"); the first such resend of an episode is logged;
//   * 3 resends within 10 s -> pause that category for 15 s (the audio options are open and rewrite it every frame).
#pragma once
#include <stdint.h>
#include <math.h>

namespace snd {

enum Act { kNone = 0, kSend = 1, kResend = 2, kPause = 3 };

struct Cat
{
	float sent = 1.0f;            // what the add-on last sent (1.0 = the game's own value; never sent)
	bool force = false;           // send 'want' even when equal to 'sent' (Switch everything off with a live factor != 1)
	uint64_t last_send = 0;       // tick of the last send
	uint64_t diff_since = 0;      // tick since the live factor differs from the wanted one (0 = it does not)
	uint64_t resend_t[3] = { 0, 0, 0 };
	int resend_n = 0;             // resends in resend_t (ring of the last 3)
	uint64_t paused_until = 0;
	bool episode_logged = false;  // "the game reset ..." logged for this episode (an episode ends after 2 s with the wanted factor)
	uint64_t ok_since = 0;        // tick since the live factor equals the wanted one
	unsigned sends = 0, resends = 0, pauses = 0;
};

static inline float factor_of(bool off, float level)
{
	if (off)
		return 0.0f;
	if (!(level >= 0.0f))
		return 0.0f;
	return level > 1.0f ? 1.0f : level;
}

static inline bool differs(float a, float b) { return !(fabsf(a - b) <= 0.001f); }

// live_ok: the live factor could be read; can_send: preconditions hold (SoundCtrl found, hook ready, not loading)
static inline Act decide(Cat &c, float want, float live, bool live_ok, uint64_t now, bool can_send)
{
	if (!can_send)
		return kNone;
	if (c.force || differs(want, c.sent))
	{
		c.force = false;
		c.diff_since = 0;
		c.episode_logged = false;
		c.paused_until = 0;
		c.resend_n = 0;
		return kSend;
	}
	if (c.paused_until && now < c.paused_until)
		return kNone;
	if (c.paused_until && now >= c.paused_until)
	{
		c.paused_until = 0;
		c.resend_n = 0;
	}
	if (!differs(want, 1.0f) || !live_ok || !differs(live, want))
	{
		c.diff_since = 0;
		if (live_ok && !differs(live, want))
		{
			if (!c.ok_since)
				c.ok_since = now ? now : 1;
			if (now - c.ok_since >= 2000)
				c.episode_logged = false;
		}
		return kNone;
	}
	c.ok_since = 0;
	if (!c.diff_since)
		c.diff_since = now ? now : 1;
	if (now - c.diff_since < 1000 || (c.last_send && now - c.last_send < 3000))
		return kNone;
	// 3 resends within 10 s -> pause 15 s
	int recent = 0;
	for (int i = 0; i < 3; ++i)
		if (c.resend_t[i] && now - c.resend_t[i] < 10000)
			++recent;
	if (recent >= 3)
	{
		c.paused_until = now + 15000;
		c.diff_since = 0; // after the pause the 1 s rule starts again
		++c.pauses;
		for (int i = 0; i < 3; ++i)
			c.resend_t[i] = 0;
		return kPause;
	}
	c.resend_t[c.resend_n % 3] = now;
	++c.resend_n;
	return kResend;
}

// after a send: what was sent and when
static inline void sent(Cat &c, float f, uint64_t now, bool resend)
{
	c.sent = f;
	c.last_send = now ? now : 1;
	c.diff_since = 0;
	++c.sends;
	if (resend)
		++c.resends;
}

} // namespace snd
