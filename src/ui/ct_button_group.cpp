// ct_button_group.cpp - UI7 exclusive radio-button group implementation.
// Authoritative spec: docs/ui/18-ui7-basic-widgets-architecture.md D5.

#include "ct_button_group.h"

#include <algorithm>
#include <cstddef>
#include <iterator>

#include "ct_radio_button.h"

namespace crisp::ui {

std::shared_ptr<CtButtonGroup> CtButtonGroup::create() {
    return std::make_shared<CtButtonGroup>(CtCreateKey{});
}

CtButtonGroup::CtButtonGroup(CtCreateKey) noexcept {}

bool CtButtonGroup::sameOwner(const std::weak_ptr<CtRadioButton>& lhs,
                              const std::weak_ptr<CtRadioButton>& rhs) noexcept {
    return !lhs.owner_before(rhs) && !rhs.owner_before(lhs);
}

void CtButtonGroup::add(const std::shared_ptr<CtRadioButton>& radio) {
    if (!assertSameThread() || !radio)
        return;
    for (const auto& entry : m_radios) {
        if (sameOwner(entry, radio))
            return;
    }
    m_radios.emplace_back(radio);
}

void CtButtonGroup::remove(const std::shared_ptr<CtRadioButton>& radio) {
    if (!assertSameThread() || !radio)
        return;
    const std::size_t before = m_radios.size();
    m_radios.erase(
        std::remove_if(m_radios.begin(), m_radios.end(),
                       [&radio](const std::weak_ptr<CtRadioButton>& entry) {
                           return sameOwner(entry, radio);
                       }),
        m_radios.end());
    if (m_radios.size() != before)
        radio->detachGroup(this);
}

void CtButtonGroup::notifyChecked(const CtRadioButton* sender) {
    if (!assertSameThread())
        return;
    std::size_t index = 0;
    while (index < m_radios.size()) {
        const std::weak_ptr<CtRadioButton> entry = m_radios[index];
        const std::shared_ptr<CtRadioButton> radio = entry.lock();
        if (!radio) {
            m_radios.erase(std::next(
                m_radios.begin(),
                static_cast<std::vector<std::weak_ptr<CtRadioButton>>::difference_type>(
                    index)));
            continue;
        }
        if (radio.get() != sender)
            radio->setChecked(false);
        // A toggled handler may add/remove radios. Re-locate this entry by
        // owner identity so no iterator survives the callback.
        const auto found = std::find_if(
            m_radios.begin(), m_radios.end(),
            [&entry](const std::weak_ptr<CtRadioButton>& current) {
                return sameOwner(entry, current);
            });
        if (found == m_radios.end())
            continue;
        index = static_cast<std::size_t>(std::distance(m_radios.begin(), found)) + 1;
    }
}

} // namespace crisp::ui
