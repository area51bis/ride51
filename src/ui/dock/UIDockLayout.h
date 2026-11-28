/*
 * ui/dock/UIDockLayout.h - Saving and loading the layout of a dock area
 * (03 §6, 13 §1: config/<app>/layout.json).
 *
 * The layout names panels by id, never by position, and sizes are in
 * units of the style it was saved in; "unit" says how many pixels each is
 * (8 x 16 retro, 1 x 1 modern, times the screen's scale), so one layout
 * serves both styles: read in the other, it is converted. Without "unit",
 * the area's:
 *
 *   "unit":     [w, h],
 *   "docked":   <node>,
 *   "floating": [ { "frame": [x, y, w, h], "panels": [ "id" ] } ],
 *   "hidden":   [ "id", ... ],
 *   "panels":   { "id": { "mode": "docked" | "float" | "window",
 *                         "anchor": "left" | "right" | "top" | "bottom",
 *                         "windowSize": [w, h], "dockedSize": units }, ... }
 *
 *   <node> = "documents"
 *          | { "split": "horizontal" | "vertical",
 *              "panes": [ { "size": units, "node": <node> }, ... ] }
 *          | { "panels": [ "id", ... ], "current": "id" }
 *
 * "horizontal" puts the panes side by side. Panels in window mode are
 * listed only under "panels" (their mode opens their windows, unless they
 * are hidden); "windowSize" is the window's client size, kept while it is
 * closed (absent: none yet); "dockedSize" the size its docked group had
 * across its side when it left it (to float or go to a window), which it
 * gets back when docked again. Without a window host they float. The file adds the stored
 * layouts (writeStore, readStore): "default": <layout> and "named":
 * [ { "name": "...", "layout": <layout> } ].
 *
 * Loading repairs what it can, and says so (UI_DOCK_LAYOUT_REPAIRED, each
 * repair logged): unknown or repeated panels are dropped, panels whose
 * mode does not match where they are listed are moved, empty groups and
 * splits removed, a split with one pane replaced by it, nested splits of
 * one direction merged, bad sizes and frames replaced by defaults, bad
 * values ignored. Panels the layout does not name (new ones) go where
 * their mode and side say. Without the document area exactly once in the
 * docked tree (or with no docked tree), the layout is unusable: the
 * default layout is used (UI_DOCK_LAYOUT_DEFAULT). Whatever the input, the
 * result is a valid layout (check()). The maximized state is not saved.
 */
#ifndef UI_DOCK_DOCK_LAYOUT_H
#define UI_DOCK_DOCK_LAYOUT_H

#include "ui/dock/UIDockArea.h"

class UIDockLayout {
public:
    /* Writes the members of a layout (inside an object the caller opened). */
    static void               write(const UIDockArea &area, CoreJsonWriter *w);
    static UIDockLayoutResult read(UIDockArea &area, const CoreJsonValue *doc);
    /* The stored default and named layouts. */
    static void               writeStore(const UIDockArea &area, CoreJsonWriter *w);
    static void               readStore(UIDockArea &area, const CoreJsonValue *doc);
    /* The invariants of a dock area; the first broken one goes to `why`. */
    static bool               check(const UIDockArea &area, CoreStrBuf *why);

private:
    struct Reader;

    static void         writeNode(const UIDockNode *node, CoreJsonWriter *w);
    static void         writeGroup(const UIDockGroup *group, CoreJsonWriter *w);
    static void         writePanels(const UIDockArea &area, CoreJsonWriter *w);
    static UIDockNode  *readNode(Reader &r, const CoreJsonValue *v, int depth);
    static UIDockNode  *readSplit(Reader &r, const CoreJsonValue *v, int depth);
    static UIDockGroup *readGroup(Reader &r, const CoreJsonValue *v);
    static void         readFloat(Reader &r, const CoreJsonValue *v);
    static void         readPanels(Reader &r, const CoreJsonValue *doc);
    static void         release(UIDockNode *node);
    static bool         checkNode(const UIDockArea &area, const UIDockNode *node, int *documents,
                                  int *seen, CoreStrBuf *why);
    static bool         checkGroup(const UIDockArea &area, const UIDockGroup *group,
                                   int *seen, CoreStrBuf *why);
    static bool         checkPlaces(const UIDockArea &area, int *seen, CoreStrBuf *why);
};

#endif /* UI_DOCK_DOCK_LAYOUT_H */
