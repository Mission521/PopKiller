#pragma once
#include <array>
#include "EmbeddedModelsData.h"

namespace EmbeddedModels
{
    using Features = std::array<float, FeatureCount>;

    inline bool RandomForest(Features const& features)
    {
        float score = 0.0f;
        for (int index : Roots)
        {
            while (Nodes[index].feature >= 0)
            {
                auto const& node = Nodes[index];
                index = features[node.feature] <= node.value ? node.yes : node.no;
            }
            score += Nodes[index].value;
        }
        // ONNX Runtime's binary classifier treats the single nonnegative vote
        // sum as the score of label 1 and gives ties to label 0.
        return score > 0.5f;
    }

    inline bool LogisticRegression(Features const& features)
    {
        float scores[2]{};
        for (unsigned i = 0; i < FeatureCount; ++i)
        {
            float scaled = (features[i] - Offsets[i]) * Scales[i];
            scores[0] += scaled * Coefficients[i];
            scores[1] += scaled * Coefficients[FeatureCount + i];
        }
        return scores[1] + Intercepts[1] > scores[0] + Intercepts[0];
    }

    inline bool Predict(Features const& features)
    {
        return RandomForest(features) && LogisticRegression(features);
    }
}
