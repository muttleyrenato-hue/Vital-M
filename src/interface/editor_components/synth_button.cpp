/* Copyright 2013-2019 Matt Tytel
 *
 * vital is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * vital is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with vital.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "synth_button.h"

#include "default_look_and_feel.h"
#include "full_interface.h"
#include "synth_strings.h"
#include "synth_gui_interface.h"
#include "synth_section.h"
#include "text_look_and_feel.h"

void OpenGlShapeButtonComponent::render(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  Colour active_color;
  Colour hover_color;
  if (button_->getToggleState() && use_on_colors_) {
    if (down_)
      active_color = on_down_color_;
    else
      active_color = on_normal_color_;

    hover_color = on_hover_color_;
  }
  else {
    if (down_)
      active_color = off_down_color_;
    else
      active_color = off_normal_color_;

    hover_color = off_hover_color_;
  }

  if (!down_)
    active_color = active_color.interpolatedWith(hover_color, hover_amount_);

  shape_.setColor(active_color);
  shape_.render(open_gl, animate);
};

void OpenGlShapeButtonComponent::incrementHover() {
  if (hover_)
    hover_amount_ = std::min(1.0f, hover_amount_ + kHoverInc);
  else
    hover_amount_ = std::max(0.0f, hover_amount_ - kHoverInc);
}

void OpenGlButtonComponent::setColors() {
  if (button_->findParentComponentOfClass<SynthGuiInterface>() == nullptr)
    return;

  body_color_ = button_->findColour(Skin::kBody, true);
  if (style_ == kTextButton || style_ == kJustText || style_ == kHardwareButton || style_ == kRockerButton) {
    on_color_ = button_->findColour(Skin::kIconButtonOn, true);
    on_pressed_color_ = button_->findColour(Skin::kIconButtonOnPressed, true);
    on_hover_color_ = button_->findColour(Skin::kIconButtonOnHover, true);
    off_color_ = button_->findColour(Skin::kIconButtonOff, true);
    off_pressed_color_ = button_->findColour(Skin::kIconButtonOffPressed, true);
    off_hover_color_ = button_->findColour(Skin::kIconButtonOffHover, true);
    background_color_ = button_->findColour(Skin::kTextComponentBackground, true);
  }
  else if (style_ == kPowerButton) {
    on_color_ = button_->findColour(Skin::kPowerButtonOn, true);
    on_pressed_color_ = button_->findColour(Skin::kOverlayScreen, true);
    on_hover_color_ = button_->findColour(Skin::kLightenScreen, true);
    off_color_ = button_->findColour(Skin::kPowerButtonOff, true);
    off_pressed_color_ = on_pressed_color_;
    off_hover_color_ = on_hover_color_;
    background_color_ = on_color_;
  }
  else if (style_ == kUiButton) {
    if (primary_ui_button_) {
      on_color_ = button_->findColour(Skin::kUiActionButton, true);
      on_pressed_color_ = button_->findColour(Skin::kUiActionButtonPressed, true);
      on_hover_color_ = button_->findColour(Skin::kUiActionButtonHover, true);
    }
    else {
      on_color_ = button_->findColour(Skin::kUiButton, true);
      on_pressed_color_ = button_->findColour(Skin::kUiButtonPressed, true);
      on_hover_color_ = button_->findColour(Skin::kUiButtonHover, true);
    }
    background_color_ = button_->findColour(Skin::kUiButtonText, true);
  }
  else if (style_ == kLightenButton) {
    on_color_ = Colours::transparentWhite;
    on_pressed_color_ = button_->findColour(Skin::kOverlayScreen, true);
    on_hover_color_ = button_->findColour(Skin::kLightenScreen, true);
    off_color_ = on_color_;
    off_pressed_color_ = on_pressed_color_;
    off_hover_color_ = on_hover_color_;
    background_color_ = on_color_;
  }
}

void OpenGlButtonComponent::renderTextButton(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  Colour active_color;
  Colour hover_color;
  if (button_->getToggleState() && show_on_colors_) {
    if (down_)
      active_color = on_pressed_color_;
    else
      active_color = on_color_;

    hover_color = on_hover_color_;
  }
  else {
    if (down_)
      active_color = off_pressed_color_;
    else
      active_color = off_color_;

    hover_color = off_hover_color_;
  }

  if (!down_)
    active_color = active_color.interpolatedWith(hover_color, hover_amount_);

  background_.setRounding(findValue(Skin::kLabelBackgroundRounding));
  if (!text_.isActive()) {
    background_.setColor(active_color);
    background_.render(open_gl, animate);
    return;
  }

  if (style_ != kJustText) {
    background_.setColor(background_color_);
    background_.render(open_gl, animate);
  }
  text_.setColor(active_color);
  text_.render(open_gl, animate);
}

void OpenGlButtonComponent::renderRockerButton(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  // Recessed 1970s rocker: black bezel, dark well, then a lever cap that is orange when on and
  // warm grey when off. The cap is raised at the bottom when on and at the top when off.
  bool is_on = button_->getToggleState() && show_on_colors_;
  float width = std::max(1, button_->getWidth());
  float height = std::max(1, button_->getHeight());

  auto place = [&](float x_px, float y_px, float w_px, float h_px) {
    background_.setQuad(0, -1.0f + 2.0f * x_px / width, -1.0f + 2.0f * y_px / height,
                        2.0f * w_px / width, 2.0f * h_px / height);
  };
  float well = std::min(1.5f, height * 0.12f);
  float cap = well + std::min(2.0f, height * 0.12f);
  float cap_w = std::max(1.0f, width - 2.0f * cap);
  float cap_h = std::max(1.0f, height - 2.0f * cap);

  background_.setRounding(3.0f);
  place(0.0f, 0.0f, width, height);
  background_.setColor(Colour(0xff050505));
  background_.render(open_gl, animate);

  background_.setRounding(2.5f);
  place(0.75f, 0.75f, width - 1.5f, height - 1.5f);
  background_.setColor(Colour(0xff2c2926));
  background_.render(open_gl, animate);

  background_.setRounding(2.5f);
  place(well, well, width - 2.0f * well, height - 2.0f * well);
  background_.setColor(Colour(0xff0b0a09));
  background_.render(open_gl, animate);

  Colour face = is_on ? Colour(0xffe8661a) : Colour(0xff45423d);
  if (down_)
    face = face.darker(0.25f);
  else
    face = face.interpolatedWith(Colours::white, hover_amount_ * 0.12f);

  background_.setRounding(2.0f);
  place(cap, cap, cap_w, cap_h);
  background_.setColor(face);
  background_.render(open_gl, animate);

  // Lever tilt: the raised half catches the light, the pressed half falls into shadow.
  float half = cap_h * 0.5f;
  Colour lit = face.interpolatedWith(Colours::white, is_on ? 0.22f : 0.16f);
  Colour shade = face.darker(0.25f);
  background_.setRounding(1.5f);
  place(cap, is_on ? cap + half : cap, cap_w, half);
  background_.setColor(lit);
  background_.render(open_gl, animate);
  place(cap, is_on ? cap : cap + half, cap_w, half);
  background_.setColor(shade);
  background_.render(open_gl, animate);

  background_.setQuad(0, -1.0f, -1.0f, 2.0f, 2.0f);

  if (text_.isActive()) {
    text_.setColor(is_on ? Colour(0xff1c0b02) : Colour(0xfff2efe6));
    text_.render(open_gl, animate);
  }
}

void OpenGlButtonComponent::renderHardwareButton(OpenGlWrapper& open_gl, bool animate) {
  // Hardware buttons share the recessed rocker look; on is orange, off is warm grey.
  renderRockerButton(open_gl, animate);
}

void OpenGlButtonComponent::renderPowerButton(OpenGlWrapper& open_gl, bool animate) {
  incrementHover();

  float width = std::max(1, button_->getWidth());
  float height = std::max(1, button_->getHeight());
  float radius = std::min(width, height) * 0.2f;
  float radius_x = 2.0f * radius / width;
  float radius_y = 2.0f * radius / height;
  auto setCircle = [this, radius_x, radius_y](OpenGlQuad& quad, float scale, float x, float y) {
    float scaled_x = radius_x * scale;
    float scaled_y = radius_y * scale;
    quad.setQuad(0, x - scaled_x, y - scaled_y, 2.0f * scaled_x, 2.0f * scaled_y);
  };
  constexpr float kCenter = 0.0f;
  bool is_on = button_->getToggleState() && show_on_colors_;

  if (is_on) {
    setCircle(glow_, 1.0f, kCenter, kCenter);
    glow_.setColor(Colour(0xffff7a1a).withAlpha(0.42f + hover_amount_ * 0.18f));
    glow_.render(open_gl, animate);
  }

  setCircle(background_, 0.82f, kCenter, kCenter);
  background_.setColor(Colour(0xff121110));
  background_.render(open_gl, animate);

  setCircle(background_, 0.72f, kCenter, kCenter);
  background_.setColor(Colour(0xff62584c));
  background_.render(open_gl, animate);

  setCircle(background_, 0.61f, kCenter, kCenter);
  background_.setColor(is_on ? Colour(0xff54270e) : Colour(0xff2a2826));
  background_.render(open_gl, animate);

  if (is_on) {
    setCircle(background_, 0.46f, kCenter, kCenter);
    background_.setColor(Colour(0xffff7a1a));
    background_.render(open_gl, animate);

    setCircle(background_, 0.09f, -radius_x * 0.16f, radius_y * 0.16f);
    background_.setColor(Colour(0xfff2efe9).withAlpha(0.9f));
    background_.render(open_gl, animate);
  }
}

void OpenGlButtonComponent::renderUiButton(OpenGlWrapper& open_gl, bool animate) {
  bool enabled = button_->isEnabled();
  incrementHover();

  Colour active_color;
  if (down_)
    active_color = on_pressed_color_;
  else
    active_color = on_color_;

  if (!down_ && enabled)
    active_color = active_color.interpolatedWith(on_hover_color_, hover_amount_);

  background_.setRounding(findValue(Skin::kLabelBackgroundRounding));
  background_.setColor(active_color);
  background_.render(open_gl, animate);
  
  text_.setColor(background_color_);
  if (!enabled) {
    text_.setColor(on_color_);

    float border_x = 4.0f / button_->getWidth();
    float border_y = 4.0f / button_->getHeight();
    background_.setQuad(0, -1.0f + border_x, -1.0f + border_y, 2.0f - 2.0f * border_x, 2.0f - 2.0f * border_y);
    background_.setColor(body_color_);
    background_.render(open_gl, animate);
    
    background_.setQuad(0, -1.0f, -1.0f, 2.0f, 2.0f);
  }

  text_.render(open_gl, animate);
}

void OpenGlButtonComponent::renderLightenButton(OpenGlWrapper& open_gl, bool animate) {
  bool enabled = button_->isEnabled();
  incrementHover();

  Colour active_color;
  if (down_)
    active_color = on_pressed_color_;
  else
    active_color = on_color_;

  if (!down_ && enabled)
    active_color = active_color.interpolatedWith(on_hover_color_, hover_amount_);

  background_.setRounding(findValue(Skin::kLabelBackgroundRounding));
  background_.setColor(active_color);
  background_.render(open_gl, animate);
}

void OpenGlButtonComponent::incrementHover() {
  if (hover_)
    hover_amount_ = std::min(1.0f, hover_amount_ + kHoverInc);
  else
    hover_amount_ = std::max(0.0f, hover_amount_ - kHoverInc);
}

void OpenGlToggleButton::resized() {
  static constexpr float kUiButtonSizeMult = 0.45f;
 
  ToggleButton::resized();
  SynthSection* section = findParentComponentOfClass<SynthSection>();
  getGlComponent()->setText();
  getGlComponent()->background().markDirty();
  if (section) {
    if (getGlComponent()->style() == OpenGlButtonComponent::kUiButton) {
      getGlComponent()->text().setFontType(PlainTextComponent::kLight);
      getGlComponent()->text().setTextSize(kUiButtonSizeMult * getHeight());
    }
    else
      getGlComponent()->text().setTextSize(section->findValue(Skin::kButtonFontSize));
    if (getGlComponent()->style() == OpenGlButtonComponent::kHardwareButton)
      getGlComponent()->text().setFontType(PlainTextComponent::kLight);
    button_component_.setColors();
  }
}

SynthButton::SynthButton(String name) : OpenGlToggleButton(name), string_lookup_(nullptr) {
  getGlComponent()->setStyle(OpenGlButtonComponent::kRockerButton);
  if (!vital::Parameters::isParameter(name.toStdString()))
    return;
}

void SynthButton::clicked(const ModifierKeys& modifiers) {
  OpenGlToggleButton::clicked(modifiers);

  if (!modifiers.isPopupMenu()) {
    for (SynthButton::ButtonListener* listener : button_listeners_)
      listener->guiChanged(this);
  }
}

String SynthButton::getTextFromValue(bool on) {
  int lookup = on ? 1 : 0;

  if (string_lookup_)
    return string_lookup_[lookup];

  return strings::kOffOnNames[lookup];
}

void SynthButton::handlePopupResult(int result) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  SynthBase* synth = parent->getSynth();

  if (result == kArmMidiLearn)
    synth->armMidiLearn(getName().toStdString());
  else if (result == kClearMidiLearn)
    synth->clearMidiLearn(getName().toStdString());
}

void SynthButton::mouseDown(const MouseEvent& e) {
  SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
  if (parent == nullptr)
    return;

  SynthBase* synth = parent->getSynth();

  if (e.mods.isPopupMenu()) {
    OpenGlToggleButton::mouseExit(e);

    PopupItems options;
    options.addItem(kArmMidiLearn, "Learn MIDI Assignment");
    if (parent->getSynth()->isMidiMapped(getName().toStdString()))
      options.addItem(kClearMidiLearn, "Clear MIDI Assignment");

    SynthSection* parent = findParentComponentOfClass<SynthSection>();
    parent->showPopupSelector(this, e.getPosition(), options, [=](int selection) { handlePopupResult(selection); });
  }
  else {
    OpenGlToggleButton::mouseDown(e);
    synth->beginChangeGesture(getName().toStdString());
  }
}

void SynthButton::mouseUp(const MouseEvent& e) {
  if (!e.mods.isPopupMenu()) {
    OpenGlToggleButton::mouseUp(e);

    SynthGuiInterface* parent = findParentComponentOfClass<SynthGuiInterface>();
    if (parent)
      parent->getSynth()->endChangeGesture(getName().toStdString());
  }
}

void SynthButton::addButtonListener(SynthButton::ButtonListener* listener) {
  button_listeners_.push_back(listener);
}
