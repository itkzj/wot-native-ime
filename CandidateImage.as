package {
    import flash.display.Bitmap;
    import flash.display.BitmapData;
    import flash.display.Stage;
    import flash.geom.Rectangle;
    import flash.utils.ByteArray;

    internal final class CandidateImage {
        private static var bitmap:Bitmap;

        // The native IME supplies physical pixels; the lobby positions children in UI units.
        public static function showOn(movie:Stage, screen:Rectangle, field:Rectangle, image:Array):Boolean {
            clear();
            if (!movie || !screen || !field || !image || image.length != 3 || !(image[2] is String)) return false;
            var width:int = int(image[0]), height:int = int(image[1]);
            if (width != image[0] || height != image[1] || width <= 0 || height <= 0 || width > 2048 ||
                height > 512 || width * height > 524288 || movie.stageWidth <= 0) return false;
            var hex:String = image[2];
            var bytesExpected:int = width * height * 4;
            if (!hex.length || hex.length % 2 || hex.length > 2 * (bytesExpected + (bytesExpected >>> 8) + 64) ||
                /[^0-9a-f]/.test(hex)) return false;
            var pixels:ByteArray = new ByteArray();
            var data:BitmapData;
            try {
                for (var i:int = 0; i < hex.length; i += 2) pixels.writeByte(parseInt(hex.substr(i, 2), 16));
                pixels.uncompress();
                if (pixels.length != bytesExpected) return false;
                pixels.position = 0;
                data = new BitmapData(width, height, false);
                data.setPixels(data.rect, pixels);
                // The 56px Sogou horizontal skin puts all candidate glyphs in rows 32..47.
                // Only trim its reading line when its separator and frame colors match.
                if (height == 56 && width >= 40 && data.getPixel(2, 26) == 0xd8d8d8 &&
                    data.getPixel(width >> 1, 26) == 0xd8d8d8 && data.getPixel(2, 55) == 0xb5c5d2)
                    candidateRow = new Rectangle(0, 31, width, 18);
                bitmap = new Bitmap(data);
                movie.addChild(bitmap);
                position(movie, screen, field);
                // A later caret snapshot may reveal an image-only page that starts at the bottom edge.
                return bitmap.visible;
            } catch (error:Error) {
                if (bitmap) clear();
                else if (data) data.dispose();
            }
            return false;
        }

        private static var candidateRow:Rectangle;

        public static function position(movie:Stage, screen:Rectangle, field:Rectangle):void {
            if (!bitmap || bitmap.parent !== movie || !screen || !field || !movie.stageWidth) return;
            var data:BitmapData = bitmap.bitmapData;
            var available:Number = Math.max(0, screen.bottom - field.bottom);
            var scale:Number = Math.min(screen.width / movie.stageWidth, screen.width / data.width);
            var crop:Rectangle = candidateRow && available < scale * data.height ? candidateRow : null;
            var height:Number = crop ? crop.height : data.height;
            scale = Math.min(scale, available / height);
            bitmap.visible = scale > 0;
            if (!bitmap.visible) return;
            var old:Rectangle = bitmap.scrollRect;
            if (crop ? !old || !old.equals(crop) : old != null) bitmap.scrollRect = crop;
            bitmap.scaleX = bitmap.scaleY = scale;
            bitmap.smoothing = scale != 1;
            bitmap.x = Math.max(screen.left, Math.min(field.left, screen.right - data.width * scale));
            bitmap.y = field.bottom + Math.min(2, available - height * scale);
            if (movie.getChildAt(movie.numChildren - 1) !== bitmap) movie.setChildIndex(bitmap, movie.numChildren - 1);
        }

        public static function clear():void {
            candidateRow = null;
            if (!bitmap) return;
            if (bitmap.parent) bitmap.parent.removeChild(bitmap);
            bitmap.bitmapData.dispose();
            bitmap = null;
        }
    }
}
