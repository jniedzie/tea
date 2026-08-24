//  Event.cpp
//
//  Created by Jeremi Niedziela on 04/08/2023.

#include "Event.hpp"

#include "EventProcessor.hpp"
#include "Helpers.hpp"

using namespace std;

#include "Helpers.hpp"

using namespace std;

Event::Event() {
  try {
    config.GetExtraEventCollections(extraCollectionsDescriptions);
  } catch (const Exception& e) {
    hasExtraCollections = false;
  }
  try {
    config.GetValue("metBranchName", metBranchName);
  } catch (const Exception &e) {
    warn() << "MET branch not specified -- will assume MET" << endl;
    metBranchName = "MET";
  }
}

Event::~Event() {}

void Event::Reset() {
  extraCollections.clear();
  // Clearing just the type marker (not the value maps) is enough to hide a stale
  // Set()/SetVector() from a previous event, since HasCustomValue() checks this map.
  customValuesTypes.clear();
  // Physics objects are reused across events just like the event itself, so their custom values
  // have to be dropped here as well.
  PhysicsObject::ClearAllCustomValues();
  metUpdatedBranchName.clear();
}

void Event::UpdateMetVariables(string newBranchName, float pt, float phi) {
  Set<float>(newBranchName + "_pt", pt);
  Set<float>(newBranchName + "_phi", phi);
  metUpdatedBranchName = newBranchName;
}

string Event::GetUpdatedMetBranchName() {
  if (!metUpdatedBranchName.empty()) {
    return metUpdatedBranchName;
  }
  return metBranchName; 
}

float Event::GetMetPt() { 
  if (!metUpdatedBranchName.empty()) {
    return GetFloat(metUpdatedBranchName + "_pt");
  }
  return GetFloat(metBranchName + "_pt"); 
}

float Event::GetMetPhi() { 
  if (!metUpdatedBranchName.empty()) {
    return GetFloat(metUpdatedBranchName + "_phi");
  }
  return GetFloat(metBranchName + "_phi"); 
}

void Event::UpdateMetVariables(string newBranchName, float pt, float phi) {
  SetFloat(newBranchName + "_pt", pt);
  SetFloat(newBranchName + "_phi", phi);
  metUpdatedBranchName = newBranchName;
}

string Event::GetUpdatedMetBranchName() {
  if (!metUpdatedBranchName.empty()) {
    return metUpdatedBranchName;
  }
  return metBranchName; 
}

float Event::GetMetPt() { 
  if (!metUpdatedBranchName.empty()) {
    return GetFloat(metUpdatedBranchName + "_pt");
  }
  return GetFloat(metBranchName + "_pt"); 
}

float Event::GetMetPhi() { 
  if (!metUpdatedBranchName.empty()) {
    return GetFloat(metUpdatedBranchName + "_phi");
  }
  return GetFloat(metBranchName + "_phi"); 
}

template <typename First, typename... Rest>
bool Event::tryGet(shared_ptr<PhysicsObject> physicsObject, string branchName, pair<float, float> cuts) {
  try {
    First value = physicsObject->Get(branchName);
    return value >= cuts.first && value <= cuts.second;
  } catch (BadTypeException& e) {
    if constexpr (sizeof...(Rest) > 0) {
      return tryGet<Rest...>(physicsObject, branchName, cuts);
    } else {
      fatal() << e.what() << endl;
      gErrorIgnoreLevel = kFatal;
      exit(1);
    }
  }
}

bool Event::checkCuts(shared_ptr<PhysicsObject> physicsObject, string branchName, pair<float, float> cuts) {
  // avoiding undefined cuts
  if (cuts.first == 0.0 && cuts.second == 0.0) {
    warn() << "Undefined cuts for branch " << branchName << endl;
    return true;
  }
  // important: checking float first makes things much faster, since most branches are floats
  return tryGet<Float_t, Double_t, Bool_t, UChar_t, UInt_t, Int_t, UShort_t, Short_t>(physicsObject, branchName, cuts);
}

void Event::AddExtraCollections() {
  if (!hasExtraCollections) return;

  for (auto& [name, extraCollection] : extraCollectionsDescriptions) {
    auto newCollection = make_shared<PhysicsObjects>();

    for (auto inputCollectionName : extraCollection.inputCollections) {
      shared_ptr<PhysicsObjects> inputCollection;

      try {
        inputCollection = GetCollection(inputCollectionName);
      } catch (const Exception& e) {
        error() << "Couldn't find collection " << inputCollectionName << " for extra collection " << name << endl;
        continue;
      }

      for (auto physicsObject : *inputCollection) {
        bool passes = true;

        for (auto& [branchName, flag] : extraCollection.flags) {
          passes = checkCuts(physicsObject, branchName, {flag, flag});
          if (!passes) break;
        }
        if (!passes) continue;

        for (auto& [branchName, cuts] : extraCollection.allCuts) {
          passes = checkCuts(physicsObject, branchName, cuts);
          if (!passes) break;
        }
        if (!passes) continue;

        newCollection->push_back(physicsObject);
      }
    }
    extraCollections.insert({name, newCollection});
  }
}
