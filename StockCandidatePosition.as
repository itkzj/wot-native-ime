package {
    import IME_fla.MainTimeline;
    import flash.display.MovieClip;
    import flash.text.TextFieldAutoSize;
    import flash.text.TextFormat;
    import flash.geom.Point;
    import flash.geom.Rectangle;
    import flash.system.ApplicationDomain;
    import flash.text.TextField;
    import flash.text.TextFieldType;

    // Scaleform supplies SendIMEMessage on the loaded movie instance.
    public dynamic class StockCandidatePosition extends MainTimeline {
        private var reportedCorrection:Boolean;
        private const rowFormat:TextFormat = CandidateSkin.format();

        override public function CreateList(count:Number, first:Number):* {
            super.CreateList(count, first);
            // CreateList reloads the client's defaults. SetList then applies these colors and size to every row.
            SetCandidateListProps(-1, -1, -1, -1, -1, -1, -1);
        }

        override public function SetCandidateListProps(color:Number, selectedColor:Number, background:Number,
                selectedBackground:Number, size:Number, indexBackground:Number, selectedIndexBackground:Number):* {
            return super.SetCandidateListProps(Number(rowFormat.color), Number(rowFormat.color), background,
                selectedBackground, Number(rowFormat.size), indexBackground, selectedIndexBackground);
        }

        override public function DisplayCallback(selected:Number):* {
            // SetList has already filled the rows and applied the selection. This callback owns layout.
            if (!list_mc) return;
            var width:Number = 100;
            var limit:Number = stage && stage.scaleX > 0 ? stage.stageWidth / stage.scaleX - 8 : Number.POSITIVE_INFINITY;
            var y:Number = 3;
            var selectedY:Number = 0;
            var selectedHeight:Number = 0;
            var rows:Array = list_mc.skinRows || (list_mc.skinRows = []);
            var wrapped:Array = list_mc.wrappedLabels || (list_mc.wrappedLabels = []);
            for (var i:int = 0; i < list_mc.numChildren; ++i) {
                var row:MovieClip = list_mc.getChildByName("Character" + i) as MovieClip;
                if (!row || !row.visible) continue;
                var number:TextField = row.ID as TextField;
                var value:TextField = row.Value as TextField;
                if (rows[i] !== row) {
                    rows[i] = row;
                    value.embedFonts = number.embedFonts = false;
                    value.autoSize = number.autoSize = TextFieldAutoSize.LEFT;
                    value.defaultTextFormat = number.defaultTextFormat = rowFormat;
                    number.setTextFormat(rowFormat);
                    value.setTextFormat(rowFormat);
                    wrapped[i] = null;
                    number.x = 8;
                }
                var caption:String = value.text;
                number.alpha = caption.length ? 1 : 0.25;
                value.x = number.x + number.width + 2;
                var available:Number = Math.max(24, limit - value.x - 8);
                if (value.wordWrap && (wrapped[i] !== caption || value.width != available)) value.wordWrap = false;
                if (!value.wordWrap && value.width > available) {
                    value.multiline = true;
                    value.wordWrap = true;
                    value.width = available;
                    wrapped[i] = caption;
                }
                width = Math.max(width, Math.ceil(value.x + value.width + 8));
                var h:Number = CandidateSkin.rowHeight(Math.max(value.height, number.height));
                row.y = y;
                number.y = value.y = Math.floor((h - value.height) / 2);
                if (i == selected) { selectedY = y; selectedHeight = h; }
                // Keep the original row, click surface and controller; paint behind them.
                row.bkGround_mc.alpha = row.RowNumberBackground_mc.alpha = 0;
                if (row.bkGround_mc.height != h) row.bkGround_mc.height = h;
                y += h;
            }
            for each (row in rows) {
                if (row && row.visible && row.bkGround_mc.width != width) row.bkGround_mc.width = width;
            }
            candListHeight = y > 3 ? y + 3 : 0;
            if (list_mc.skinWidth !== width || list_mc.skinHeight !== candListHeight ||
                list_mc.skinY !== selectedY || list_mc.skinHighlight !== selectedHeight) {
                CandidateSkin.paint(list_mc.graphics, width, candListHeight, selectedY, selectedHeight);
                list_mc.skinWidth = width;
                list_mc.skinHeight = candListHeight;
                list_mc.skinY = selectedY;
                list_mc.skinHighlight = selectedHeight;
            }
            isCandListOpen = true;
            if (list_mc.firstAnchorPending && stage && candListHeight > 0) {
                list_mc.firstAnchorPending = false;
                OnEnterRepositionWindow();
            } else if (stage && candListHeight > 0 && (list_mc.visible || !list_mc.initialLayoutDone)) {
                placeAtField();
            }
            if (candListHeight > 0) list_mc.initialLayoutDone = true;
        }

        private function focusedInput():TextField {
            var field:TextField = stage.focus as TextField;
            var domain:ApplicationDomain = loaderInfo.applicationDomain;
            if (!field && domain.hasDefinition("scaleform.gfx.FocusManager")) {
                var manager:Object = domain.getDefinition("scaleform.gfx.FocusManager");
                field = manager.getFocus(0) as TextField;
            }
            return field && field.stage === stage && field.type == TextFieldType.INPUT ? field : null;
        }

        private function placeAtField():int {
            try {
                var field:TextField = focusedInput();
                if (!field || field.numLines != 1 || field.scrollH != 0 || field.displayAsPassword || inputWindow_mc) return -1;
                var index:int = field.caretIndex;
                if (index < 0 || index > field.length || stage.scaleX <= 0 || stage.scaleY <= 0) return -1;
                var localX:Number;
                if (!field.length) localX = 2 + field.getLineMetrics(0).x;
                else {
                    var glyph:Rectangle = field.getCharBoundaries(Math.min(index, field.length - 1));
                    if (!glyph || glyph.isEmpty()) return -1;
                    localX = index == field.length ? glyph.right : glyph.left;
                }
                var point:Point = globalToLocal(field.localToGlobal(new Point(localX, 2)));
                var bounds:Rectangle = field.getBounds(this);
                var start:Point = stageToList(0, 0);
                var end:Point = stageToList(stage.stageWidth / stage.scaleX, stage.stageHeight / stage.scaleY);
                if (!includesCaret(bounds, point.x, point.y) || point.x < start.x || point.x > end.x ||
                    bounds.bottom <= start.y || bounds.top >= end.y || end.x <= start.x || end.y <= start.y) return -1;
                var x:Number = Math.max(start.x, Math.min(point.x, end.x - list_mc.skinWidth));
                var below:Number = end.y - bounds.bottom;
                var above:Boolean = below < candListHeight + 5 && bounds.top - start.y > below;
                var y:Number = above ? bounds.top - candListHeight - 5 : bounds.bottom + 5;
                y = Math.max(start.y, Math.min(y, end.y - candListHeight));
                if (list_mc.x != x) list_mc.x = x;
                if (list_mc.y != y) list_mc.y = y;
                if (!list_mc.visible) list_mc.visible = true;
                return above ? 1 : 0;
            } catch (error:Error) {
                // A field can leave the stage before its candidate callback completes.
            }
            return -1;
        }

        override public function RepositionCandWindow(x:Number, bottom:Number, height:Number):void {
            if (stage && list_mc && list_mc.visible && isCandListOpen && candListHeight > 0 && placeAtField() >= 0) return;
            super.RepositionCandWindow(x, bottom, height);
            if (!list_mc || list_mc.visible) return;
            // The stock handler consumes its queued frame and uses the latest caret and reading window.
            if (isCandListOpen && candListHeight > 0 && stage) {
                list_mc.firstAnchorPending = false;
                OnEnterRepositionWindow();
            } else {
                list_mc.firstAnchorPending = true;
            }
        }

        override public function RepositionWindow(x:Number, bottom:Number, readingHeight:Number,
                                                  top:Number, width:Number, height:Number):Boolean {
            if (!stage || !list_mc)
                return super.RepositionWindow(x, bottom, readingHeight, top, width, height);

            if (candListHeight > 0) {
                var side:int = placeAtField();
                if (side >= 0) return side == 1;
            }

            var anchor:Point;
            var upper:Point;
            var viewport:Rectangle;
            try {
                var sx:Number = stage.scaleX;
                var sy:Number = stage.scaleY;
                if (sx > 0 && sy > 0 && isFinite(sx) && isFinite(sy)) {
                    var field:TextField = focusedInput();
                    if (field) {
                        var bounds:Rectangle = field.getBounds(this);
                        // The battle HUD can move the input independently of the host's IME rectangle.
                        // Use the displayed input row for y, keeping the composition's own caret x.
                        if ((!field.multiline || field.numLines == 1) && bounds.width > 0 && bounds.height > 0) {
                            for (var owner:Object = field.parent; owner; owner = owner.parent) {
                                if (!("messageInputField" in owner) || owner.messageInputField !== field) continue;
                                var screenStart:Point = stageToList(0, 0);
                                var screenEnd:Point = stageToList(stage.stageWidth / sx, stage.stageHeight / sy);
                                var hostMid:Number = (bottom + top) / 2;
                                var scaled:Point = stageToList(x / sx, hostMid / sy);
                                var caretX:Number = x;
                                if (caretX < bounds.left || caretX > bounds.right ||
                                    (!includesCaret(bounds, x, hostMid) && includesCaret(bounds, scaled.x, scaled.y)))
                                    caretX = scaled.x;
                                caretX = Math.max(bounds.left, Math.min(caretX, bounds.right));
                                if (screenEnd.x > screenStart.x && screenEnd.y > screenStart.y && isFinite(caretX)) {
                                    var panelWidth:Number = Number(list_mc.skinWidth);
                                    if (panelWidth > 0) caretX = Math.max(screenStart.x, Math.min(caretX, screenEnd.x - panelWidth));
                                    return super.RepositionWindow(caretX, bounds.bottom, readingHeight, bounds.top,
                                                                  screenEnd.x, screenEnd.y);
                                }
                                break;
                            }
                        }
                        if (sx == 1 && sy == 1) return super.RepositionWindow(x, bottom, readingHeight, top, width, height);
                        var rawMid:Number = (bottom + top) / 2;
                        anchor = stageToList(x / sx, bottom / sy);
                        upper = stageToList(x / sx, top / sy);
                        // A long inline composition can extend past a single-line field before it scrolls.
                        // Accept its clipped x only when the y coordinates independently identify this line.
                        if ((!field.multiline || field.numLines == 1) && isFinite(anchor.x) &&
                            (rawMid < bounds.top || rawMid > bounds.bottom)) {
                            anchor.x = Math.max(bounds.left, Math.min(anchor.x, bounds.right));
                        }
                        if (!includesCaret(bounds, x, rawMid) && includesCaret(bounds, anchor.x, (anchor.y + upper.y) / 2)) {
                            // WoT's AbstractApplication.as_updateStage(w,h,s) stores round(w/s),
                            // round(h/s) in App and sets both Stage scales to s.
                            var appDomain:ApplicationDomain = field.root.loaderInfo.applicationDomain;
                            var app:Object = appDomain.hasDefinition("App") ? appDomain.getDefinition("App") : null;
                            var w:Number = app && app.instance && app.stage === stage ? app.appWidth : width / sx;
                            var h:Number = app && app.instance && app.stage === stage ? app.appHeight : height / sy;
                            var a:Point = stageToList(0, 0);
                            var b:Point = stageToList(w, h);
                            if (isFinite(a.x) && isFinite(a.y) && isFinite(b.x) && isFinite(b.y) && b.x > a.x && b.y > a.y)
                                viewport = new Rectangle(a.x, a.y, b.x - a.x, b.y - a.y);
                        }
                    }
                }
            } catch (error:Error) {
                // Some movies do not expose the focused field or its application domain.
            }
            if (!viewport) return super.RepositionWindow(x, bottom, readingHeight, top, width, height);
            var above:Boolean = super.RepositionWindow(anchor.x, anchor.y, readingHeight, upper.y, viewport.right, viewport.bottom);
            var panel:Rectangle = list_mc.getBounds(this);
            list_mc.x += Math.max(viewport.left, Math.min(panel.left, viewport.right - panel.width)) - panel.left;
            list_mc.y += Math.max(viewport.top, Math.min(panel.top, viewport.bottom - panel.height)) - panel.top;
            if (!reportedCorrection) {
                reportedCorrection = true;
                trace("[WotNativeIme] stock candidate position corrected");
            }
            return above;
        }

        private function includesCaret(bounds:Rectangle, x:Number, y:Number):Boolean {
            return bounds.width > 0 && bounds.height > 0 &&
                   x >= bounds.left && x <= bounds.right && y >= bounds.top && y <= bounds.bottom;
        }

        private function stageToList(x:Number, y:Number):Point {
            return globalToLocal(stage.localToGlobal(new Point(x, y)));
        }
    }
}
