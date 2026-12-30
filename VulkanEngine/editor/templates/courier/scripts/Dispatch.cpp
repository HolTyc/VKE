#include <vke/Script.hpp>

// The same button starts a shift from the title and from the results.
class Dispatch : public vke::Script {
public:
    bool results = false;

    void onStart() override {
        if (!results) return;
        auto* summary = scene().findByName("Summary");
        if (auto* label = summary ? summary->get<vke::UIComponent>() : nullptr) {
            const int count = session().get("stamps", 0);
            label->text = (count == 3 ? "Perfect shift" : "Mail delivered") +
                          std::string("     /     ") + std::to_string(count) + " of 3 stamps";
        }
    }

    void onUpdate(float) override {
        const auto* button = entity().get<vke::UIComponent>();
        if (button && button->clicked && loadScene("scenes/route1.scene")) session().clear();
    }

    VKE_SCRIPT(Dispatch, VKE_PROPERTY(results))
};
