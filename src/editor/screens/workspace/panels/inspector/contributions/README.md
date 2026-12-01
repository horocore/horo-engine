# Inspector extension contributions

[InspectorContributionProjection.cpp](InspectorContributionProjection.cpp) prepares restricted
extension data for the inspector. [InspectorContributionPresentation.cpp](InspectorContributionPresentation.cpp)
draws the selected form and returns approval and edit gestures through the frame's intent sink.
[InspectorContributionView.cpp](InspectorContributionView.cpp) checks live provider availability,
supplies localized copy and maps gestures to requests with the captured document and selection revisions.
The [workspace extension handlers](../../../extensions/README.md) own command admission and edit execution.
