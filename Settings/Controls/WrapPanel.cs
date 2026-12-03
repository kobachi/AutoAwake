using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Foundation;

namespace Kobachi.AutoAwake.Controls;

/// <summary>Lays out children in horizontal rows and wraps to the next row when the width is exceeded.</summary>
public sealed class WrapPanel : Panel {
	/// <summary>The horizontal and vertical spacing between children.</summary>
	private const double Spacing = 12;

	/// <summary>Measures the children and returns the size needed to wrap them within the available width.</summary>
	protected override Size MeasureOverride(Size availableSize) {
		double rowWidth = 0, rowHeight = 0, width = 0, height = 0;
		foreach (var child in Children) {
			if (child.Visibility == Visibility.Collapsed) continue;
			child.Measure(new Size(availableSize.Width, double.PositiveInfinity));
			var size = child.DesiredSize;
			if (rowWidth > 0 && rowWidth + Spacing + size.Width > availableSize.Width) {
				width = Math.Max(width, rowWidth);
				height += rowHeight + Spacing;
				rowWidth = 0;
				rowHeight = 0;
			}
			rowWidth += (rowWidth > 0 ? Spacing : 0) + size.Width;
			rowHeight = Math.Max(rowHeight, size.Height);
		}
		return new Size(Math.Max(width, rowWidth), height + rowHeight);
	}

	/// <summary>Arranges the children row by row, vertically centering each child within its row.</summary>
	protected override Size ArrangeOverride(Size finalSize) {
		double y = 0;
		int start = 0;
		while (start < Children.Count) {
			double rowWidth = 0, rowHeight = 0;
			int end = start;
			for (; end < Children.Count; end++) {
				var child = Children[end];
				if (child.Visibility == Visibility.Collapsed) continue;
				var size = child.DesiredSize;
				if (rowWidth > 0 && rowWidth + Spacing + size.Width > finalSize.Width) break;
				rowWidth += (rowWidth > 0 ? Spacing : 0) + size.Width;
				rowHeight = Math.Max(rowHeight, size.Height);
			}
			double x = 0;
			for (int i = start; i < end; i++) {
				var child = Children[i];
				if (child.Visibility == Visibility.Collapsed) continue;
				var size = child.DesiredSize;
				if (x > 0) x += Spacing;
				child.Arrange(new Rect(x, y + (rowHeight - size.Height) / 2, size.Width, size.Height));
				x += size.Width;
			}
			y += rowHeight + Spacing;
			start = end;
		}
		return finalSize;
	}
}
