package dev.peanuts.online;

import java.util.Objects;

/**
 * A change to the player's Nextendo account that the player confirmed on screen: what (an action word), on whom (a PID, 0 none) and to what (a value, or
 * null). Every write of the friends and profil scopes takes one and checks it names that very change, so nothing writes on its own, from a timer, or from a
 * game's call: only a confirm's own button makes one (the UI; test_nextendo_social.py checks where they are made). Plain Java.
 */
final class Confirmed {
    final String action;
    final long pid;
    final Object value;

    Confirmed(String action, long pid, Object value) { this.action = action; this.pid = pid; this.value = value; }

    /** Whether this confirm is for exactly this change */
    boolean is(String action, long pid, Object value) { return this.action.equals(action) && this.pid == pid && Objects.equals(this.value, value); }
}
