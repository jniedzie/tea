#include "ScaleFactorsManager.hpp"
//  NanoEventProcessor.cpp
//
//  Created by Jeremi Niedziela on 08/08/2023.

#include "Math/Vector2D.h"
#include "NanoEventProcessor.hpp"
#include "NanoMETXYCorr_METPhi.hpp"

using namespace std;

NanoEventProcessor::NanoEventProcessor() {
  eventProcessor = make_unique<EventProcessor>();
  auto &config = ConfigManager::GetInstance();

  try {
    config.GetValue("weightsBranchName", weightsBranchName);
  } catch (const Exception &e) {
    warn() << "Weights branch not specified in the config file! Will assume 1.0 for all events." << endl;
  }
  try {
    config.GetValue("year", year);
  } catch (const Exception &e) {
    warn() << "Year not found in the config file! Will assume 2018." << endl;
    year = "2018";
  }
  try {
    config.GetCuts(eventCuts);
  } catch (const Exception &e) { warn() << "Couldn't read eventCuts from config file " << endl; }
  try {
    config.GetValue("rhoBranchName", rhoBranchName);
  } catch (const Exception &e) {
    warn() << "rhoBranchName not specified in config -- will assume standard name fixedGridRhoFastjetAll" << endl;
    rhoBranchName = "fixedGridRhoFastjetAll";
  }
  try {
    config.GetValue("eventIDBranchName", eventIDBranchName);
  } catch (const Exception &e) {
    warn() << "eventIDBranchName not specified in config -- will assume standard name event" << endl;
    eventIDBranchName = "event";
  }
  try {
    config.GetValue("datasetName", datasetName);
  } catch (const Exception &e) {
    warn() << "datasetName not specified in config -- is needed for b-tagging SFs" << endl;
  }
}

float NanoEventProcessor::GetGenWeight(const std::shared_ptr<NanoEvent> event) {
  float weight = 1.0;
  if (weightsBranchName.empty()) { return weight; }
  try {
    weight = event->GetAs<float>(weightsBranchName);
  } catch (const std::exception &e) {
    fatal() << "Cannot read configured event weight " << weightsBranchName << ": " << e.what() << endl;
    exit(1);
  }
  return weight;
}

map<string, float> NanoEventProcessor::GetPileupScaleFactor(const std::shared_ptr<NanoEvent> event, string name) {
  auto &scaleFactorsManager = ScaleFactorsManager::GetInstance();

  float nVertices = event->Get("Pileup_nTrueInt");
  return scaleFactorsManager.GetPileupScaleFactor("pileup", nVertices);
}

map<string, float> NanoEventProcessor::GetL1PreFiringWeight(const std::shared_ptr<NanoEvent> event, string name) {
  map<string, float> weights;

  // L1PreFiringWeight only implemented for Run2 right now
  if (year != "2016preVFP" && year != "2016postVFP" && year != "2017" && year != "2018") {
    warn() << "L1PreFiringWeight only given for Run 2 -- will assume SF=1.0" << endl;
    return {{"systematic", 1.0}};
  }

  auto &config = ConfigManager::GetInstance();

  map<string, vector<bool>> applyScaleFactors;
  try {
    config.GetMap("applyScaleFactors", applyScaleFactors);
  } catch (const Exception &) {
    warn() << "Couldn't read applyScaleFactors from config -- will assume L1PreFiringWeight SF = 1.0." << endl;
    return {{"systematic", 1.0}};
  }
  if (!applyScaleFactors.count(name)) {
    error() << "L1PreFiringWeight not defined in config/files_config -- will assume SF=1.0" << endl;
    return {{"systematic", 1.0}};
  }

  map<string, map<string, string>> scaleFactors;
  try {
    config.GetMap("scaleFactors", scaleFactors);
  } catch (const Exception &e) {
    warn() << "Couldn't read scaleFactors from config (" << e.what() << ") -- will assume L1PreFiringWeight SF = 1.0."
           << endl;
    return {{"systematic", 1.0}};
  }
  if (scaleFactors.find(name) == scaleFactors.end()) {
    warn() << "L1PreFiringWeight not defined in scale_factors_config -- will assume SF=1.0" << endl;
    return {{"systematic", 1.0}};
  }

  auto extraArgs = scaleFactors[name];

  weights["systematic"] = applyScaleFactors[name][0] ? (float)event->Get(name + "_" + extraArgs["systematic"]) : 1.0f;

  if (!applyScaleFactors[name][1]) { return weights; }

  stringstream ss(extraArgs["variations"]);
  string variation;
  while (getline(ss, variation, ',')) { weights[name + "_" + variation] = event->Get(name + "_" + variation); }

  return weights;
}

map<string, float> NanoEventProcessor::GetMuonTriggerScaleFactors(const shared_ptr<NanoEvent> event, string name) {
  map<string, float> weights;
  if (!event->GetMuonTriggerScaleFactors().empty()) { return event->GetMuonTriggerScaleFactors(); }

  auto &scaleFactorsManager = ScaleFactorsManager::GetInstance();

  auto leadingMuon = asNanoMuon(eventProcessor->GetMaxPtObject(event->GetEvent(), "Muon"));
  if (!leadingMuon) {
    warn() << "No leading muon found in event -- will assume SF=1.0" << endl;
    return {{"systematic", 1.0}};
  }
  weights = scaleFactorsManager.GetMuonTriggerScaleFactors(name, leadingMuon->GetEta(), leadingMuon->GetPt());
  event->SetMuonTriggerScaleFactors(weights);

  return weights;
}

map<string, float> NanoEventProcessor::GetMediumBTaggingScaleFactors(const shared_ptr<NanoEvent> event,
                                                                     const shared_ptr<NanoJets> jets) {
  map<string, float> weights;
  bool firstIteration = true;
  if (datasetName.empty()) { return weights; }

  auto allBJets = event->GetCollection("GoodMediumBtaggedJets");

  for (auto jet : *jets) {
    bool isBJet = false;
    for (auto bJet : *allBJets) {
      if (jet->GetPhysicsObject() == bJet) {
        isBJet = true;
        break;
      }
    }
    map<string, float> weights_ = jet->GetBtaggingScaleFactors("bTaggingMedium", isBJet, datasetName);
    if (firstIteration) {
      weights = weights_;
      firstIteration = false;
      continue;
    }
    for (auto &[name, weight] : weights_) { weights[name] *= weight; }
  }
  if (firstIteration) { return {{"systematic", 1.0}}; }
  return weights;
}

map<string, float> NanoEventProcessor::GetPUJetIDScaleFactors(const shared_ptr<NanoJets> jets) {
  map<string, float> weights;
  bool firstIteration = true;
  for (auto jet : *jets) {
    map<string, float> weights_ = jet->GetPUJetIDScaleFactors("PUjetIDtight");
    if (firstIteration) {
      weights = weights_;
      firstIteration = false;
      continue;
    }
    for (auto &[name, weight] : weights_) { weights[name] *= weight; }
  }
  return weights;
}

map<string, float> NanoEventProcessor::GetMuonScaleFactors(const std::shared_ptr<NanoMuons> muonCollection) {
  map<string, float> weights;
  bool firstIteration = true;
  for (auto muon : *muonCollection) {
    if (firstIteration) {
      auto weights_loose = muon->GetEmptyScaleFactors("muonIDLoose", "muonIsoLoose", "muonReco", year);
      auto weights_tight = muon->GetEmptyScaleFactors("muonIDTight", "muonIsoTight", "muonReco", year);
      auto weights_dsa = muon->GetEmptyDSAScaleFactors("dsamuonID", "dsamuonReco_cosmic");
      for (auto &[name, weight] : weights_loose) { weights[name] = 1.0; }
      for (auto &[name, weight] : weights_tight) { weights[name] = 1.0; }
      for (auto &[name, weight] : weights_dsa) { weights[name] = 1.0; }
      firstIteration = false;
    }

    if (muon->IsDSA()) {
      auto weights_dsa = muon->GetDSAScaleFactors("dsamuonID", "dsamuonReco_cosmic");
      for (auto &[name, weight] : weights_dsa) { weights[name] *= weight; }
      // update all other variations with new systematic
      UpdateVariationWeights(weights, weights_dsa);
    } else {
      if (muon->IsTight()) {
        auto weights_tight = muon->GetScaleFactors("muonIDTight", "muonIsoTight", "muonReco", year);
        for (auto &[name, weight] : weights_tight) { weights[name] *= weight; }
        // update all other variations with new systematic
        UpdateVariationWeights(weights, weights_tight);
      } else {
        auto weights_loose = muon->GetScaleFactors("muonIDLoose", "muonIsoLoose", "muonReco", year);
        for (auto &[name, weight] : weights_loose) { weights[name] *= weight; }
        // update all other variations with new systematic
        UpdateVariationWeights(weights, weights_loose);
      }
    }
  }
  return weights;
}

void NanoEventProcessor::UpdateVariationWeights(map<string, float> &weightsToUpdate,
                                                map<string, float> &alreadyUpdatedWeights) {
  for (auto &[name, weight] : weightsToUpdate) {
    if (name == "systematic") { continue; }
    if (alreadyUpdatedWeights.find(name) != alreadyUpdatedWeights.end()) { continue; }
    weightsToUpdate[name] *= alreadyUpdatedWeights["systematic"];
  }
}

map<string, float> NanoEventProcessor::GetDSAMuonEfficiencyScaleFactors(const shared_ptr<NanoMuons> muonCollection) {
  map<string, float> weights;
  auto &scaleFactorsManager = ScaleFactorsManager::GetInstance();
  bool firstIteration = true;
  for (auto muon : *muonCollection) {
    vector<CorrectionArgType> args = {muon->GetAs<double>("pt")};
    // vector<CorrectionArgType> args = {muon->GetAs<double>("pt"), (double)fabs(muon->GetAs<float>("dxyPVTraj"))};
    if (firstIteration) {
      auto weights_setup = scaleFactorsManager.GetCustomScaleFactors("DSAEff", args);
      for (auto &[name, weight] : weights_setup) { weights[name] = 1.0; }
      firstIteration = false;
    }

    if (!muon->IsDSA()) { continue; }
    auto weights_ = scaleFactorsManager.GetCustomScaleFactors("DSAEff", args);
    for (auto &[name, weight] : weights_) { weights[name] *= weight; }
  }
  return weights;
}

pair<shared_ptr<NanoMuon>, shared_ptr<NanoMuon>> NanoEventProcessor::GetMuonPairClosestToZ(
    const std::shared_ptr<NanoEvent> event, string collection) {
  auto muons = event->GetCollection(collection);
  if (muons->size() < 2) { return {nullptr, nullptr}; }

  shared_ptr<NanoMuon> muonA;
  shared_ptr<NanoMuon> muonB;

  double zMass = 91.1876;  // GeV
  double smallestDifferenceToZmass = 999999;
  double massClosestToZ = -1;

  for (int iMuon1 = 0; iMuon1 < muons->size(); iMuon1++) {
    auto muon1 = asNanoMuon(muons->at(iMuon1));
    auto muon1fourVector = muon1->GetFourVector();

    for (int iMuon2 = iMuon1 + 1; iMuon2 < muons->size(); iMuon2++) {
      auto muon2 = asNanoMuon(muons->at(iMuon2));
      auto muon2fourVector = muon2->GetFourVector();

      double diMuonMass = (muon1fourVector + muon2fourVector).M();
      if (fabs(diMuonMass - zMass) < smallestDifferenceToZmass) {
        smallestDifferenceToZmass = fabs(diMuonMass - zMass);
        muonA = muon1;
        muonB = muon2;
      }
    }
  }

  return {muonA, muonB};
}

bool NanoEventProcessor::IsDataEvent(const std::shared_ptr<NanoEvent> event) {
  // Test 1: gen wights branch only for MC
  bool isData = false;
  if (!weightsBranchName.empty()) {
    try {
      event->Get(weightsBranchName);
    } catch (const Exception &e) { isData = true; }
  }
  // Test 2: run run = 1 for MC
  unsigned run = event->Get("run");
  if (run == 1) {
    if (isData) {
      fatal() << "Conflicting NanoEventProcessor::IsDataEvent results.";
      exit(1);
    }
    return false;
  }
  if (!isData) {
    fatal() << "Conflicting NanoEventProcessor::IsDataEvent results.";
    exit(1);
  }
  return true;
}

float NanoEventProcessor::PropagateMET(const shared_ptr<NanoEvent> event, float totalPxDifference,
                                       float totalPyDifference) {
  float metPt = event->GetMetPt();
  float metPhi = event->GetMetPhi();
  float newMetPx = metPt * cos(metPhi) - totalPxDifference;
  float newMetPy = metPt * sin(metPhi) - totalPyDifference;
  return sqrt(newMetPx * newMetPx + newMetPy * newMetPy);
}

bool NanoEventProcessor::PassesEventCuts(const shared_ptr<NanoEvent> event, shared_ptr<CutFlowManager> cutFlowManager) {
  for (auto &[cutName, cutValues] : eventCuts) {
    if (cutName.substr(0, 5) != "nano_") { continue; }

    if (cutName == "nano_applyHEMveto") {
      if (cutValues.first > 0.5 && !event->PassesHEMveto(cutValues.second)) { return false; }
    } else if (cutName == "nano_applyJetVetoMaps") {
      if (cutValues.first > 0.5 && !event->PassesJetVetoMaps()) { return false; }
    } else if (cutName == "nano_MET_pt") {
      float metPt = event->GetMetPt();
      if (!inRange(metPt, cutValues)) { return false; }
    } else {
      error() << "Unknown nano event cut: " << cutName << endl;
      continue;
    }

    if (cutFlowManager) { cutFlowManager->UpdateCutFlow(cutName); }
  }
  if (!eventProcessor->PassesEventCuts(event->GetEvent(), cutFlowManager)) { return false; }

  return true;
}

void NanoEventProcessor::ApplyPuppiMETEnergyScaleCorrections(shared_ptr<NanoEvent> event, string allJetsCollectionName,
                                                             string corT1METJetsCollectionName) {
  string metBranch = event->GetMetBranchName();
  if (metBranch.find("Puppi") == string::npos) {
    event->GetEvent()->UpdateMetVariables(metBranch + "_JES", event->GetMetPt(), event->GetMetPhi());
    return;
  }

  auto jetCollection = event->GetCollection(allJetsCollectionName);
  auto corT1METJetsCollection = event->GetCollection(corT1METJetsCollectionName);
  float rho = event->Get(rhoBranchName);
  string dataStr = IsDataEvent(event) ? "Data" : "MC";
  vector<string> jecNames = {"jecL1" + dataStr, "jecL1L2L3" + dataStr};

  float RawPuppiMET_pt = event->Get("RawPuppiMET_pt");
  float RawPuppiMET_phi = event->Get("RawPuppiMET_phi");
  ROOT::Math::Polar2DVector PuppiMET_p2D_Type1Corr(RawPuppiMET_pt, RawPuppiMET_phi);
  uint run = event->Get("run");

  for (auto jet : *jetCollection) {
    auto nanoJet = asNanoJet(jet);
    map<string, float> corrections = nanoJet->GetJetEnergyCorrections(jecNames, rho, run);
    float pt = nanoJet->Get("pt");
    float phi = nanoJet->GetPhi();
    float rawFactor = nanoJet->Get("rawFactor");
    float muonSubtrFactor = nanoJet->Get("muonSubtrFactor");

    float pt_noMuRaw = pt * (1. - rawFactor) * (1. - muonSubtrFactor);
    float pt_noMuL1 = pt_noMuRaw * corrections["jecL1" + dataStr];
    float pt_noMuL1L2L3 = pt_noMuRaw * corrections["jecL1L2L3" + dataStr];

    if (pt_noMuL1L2L3 < 15) { continue; }

    float chEmEF = nanoJet->Get("chEmEF");
    float neEmEF = nanoJet->Get("neEmEF");
    if (chEmEF + neEmEF > 0.9) { continue; }

    ROOT::Math::Polar2DVector Jet_p2D_noMuL1L2L3(pt_noMuL1L2L3, phi);
    ROOT::Math::Polar2DVector Jet_p2D_noMuL1(pt_noMuL1, phi);
    ROOT::Math::Polar2DVector Jet_p2D_corrTerMET = Jet_p2D_noMuL1L2L3 - Jet_p2D_noMuL1;
    PuppiMET_p2D_Type1Corr -= Jet_p2D_corrTerMET;
  }
  for (auto jet : *corT1METJetsCollection) {
    auto nanoJet = asNanoJet(jet);
    map<string, float> corrections = nanoJet->GetJetEnergyCorrections(jecNames, rho, run);
    float pt = nanoJet->Get("rawPt");
    float phi = nanoJet->GetPhi();
    float muonSubtrFactor = nanoJet->Get("muonSubtrFactor");

    float pt_noMuRaw = pt * (1. - muonSubtrFactor);

    float pt_noMuL1 = pt_noMuRaw * corrections["jecL1" + dataStr];
    float pt_noMuL1L2L3 = pt_noMuRaw * corrections["jecL1L2L3" + dataStr];

    if (pt_noMuL1L2L3 < 15) { continue; }
    float EmEF = nanoJet->Get("EmEF");
    if (EmEF > 0.9) { continue; }

    ROOT::Math::Polar2DVector CorrT1METJet_p2D_noMuL1L2L3(pt_noMuL1L2L3, phi);
    ROOT::Math::Polar2DVector CorrT1METJet_p2D_noMuL1(pt_noMuL1, phi);
    ROOT::Math::Polar2DVector CorrT1METJet_p2D_corrTerMET = CorrT1METJet_p2D_noMuL1L2L3 - CorrT1METJet_p2D_noMuL1;
    PuppiMET_p2D_Type1Corr -= CorrT1METJet_p2D_corrTerMET;
  }
  float newMetPt = PuppiMET_p2D_Type1Corr.R();
  float newMetPhi = PuppiMET_p2D_Type1Corr.Phi();

  event->GetEvent()->UpdateMetVariables(metBranch + "_JES", newMetPt, newMetPhi);
}

map<string, float> NanoEventProcessor::GetMETEnergyScaleScaleFactors(shared_ptr<NanoEvent> event,
                                                                     pair<float, float> metPtCuts) {
  float newMetPt = event->GetMetPt();
  map<string, float> met = {{"systematic", 1.0}};
  if (newMetPt < metPtCuts.first || newMetPt > metPtCuts.second) { met = {{"systematic", 0.0}}; }
  return met;
}

void NanoEventProcessor::ApplyJetEnergyScaleCorrections(const shared_ptr<NanoEvent> event) {
  float rho = event->Get(rhoBranchName);
  auto jets = event->GetCollection("Jet");
  bool isData = IsDataEvent(event);
  uint run = event->Get("run");

  for (auto jet : *jets) { asNanoJet(jet)->UpdateJetEnergyScaleVariables(rho, isData, run); }
}

tuple<map<string, float>, map<string, float>> NanoEventProcessor::GetJetMETEnergyScaleUncertainties(
    shared_ptr<NanoEvent> event, string allJetsCollectionName, string goodJetsCollectionName,
    string goodBJetsCollectionName, pair<float, float> goodJetCuts, pair<float, float> goodBJetCuts,
    pair<float, float> metPtCuts) {
  map<string, float> jec = {{"systematic", 1.0}};
  map<string, float> met = {{"systematic", 1.0}};

  auto baseJetCollection = event->GetCollection(allJetsCollectionName);
  auto goodJetCollection = event->GetCollection(goodJetsCollectionName);
  auto goodBJetCollection = event->GetCollection(goodBJetsCollectionName);

  auto [goodJetPtCuts, goodBJetPtCuts] = GetJetPtCuts(event, goodJetsCollectionName, goodBJetsCollectionName);
  if (goodJetPtCuts.first < 0) {
    error() << "Good jet pt cuts not defined - it is needed for jet energy resolution" << endl;
    return make_tuple(jec, met);
  }

  float rho = event->Get(rhoBranchName);

  map<string, int> nPassingGoodJets, nPassingGoodBJets;
  map<string, float> totalPxDifference, totalPyDifference;
  for (auto jet : *baseJetCollection) {
    auto nanoJet = asNanoJet(jet);
    map<string, float> uncertainties = nanoJet->GetJetEnergyCorrectionUncertainties(rho);
    float pt = nanoJet->GetPt();

    const bool isGoodJet = nanoJet->IsInCollection(goodJetCollection);
    const bool isGoodBJet = nanoJet->IsInCollection(goodBJetCollection);

    for (auto &[name, uncertainty] : uncertainties) {
      if (name == "systematic") { continue; }
      float newJetPt = pt * uncertainty;

      UpdateNPassingJetsForPt(newJetPt, name, nPassingGoodJets, nPassingGoodBJets, goodJetPtCuts, goodBJetPtCuts,
                              isGoodJet, isGoodBJet);

      string met_name = name;
      size_t pos = met_name.find("jec");
      if (pos != std::string::npos) { met_name.replace(pos, 3, "met"); }
      UpdateMETDifferenceForPt(nanoJet, newJetPt, pt, met_name, totalPxDifference, totalPyDifference);
    }
  }
  UpdateSFsForJetJEC(jec, nPassingGoodJets, nPassingGoodBJets, goodJetCuts, goodBJetCuts);
  UpdateSFsForMETJEC(event, met, totalPxDifference, totalPyDifference, metPtCuts);
  return make_tuple(jec, met);
}

tuple<pair<float, float>, pair<float, float>> NanoEventProcessor::GetJetPtCuts(const shared_ptr<NanoEvent> event,
                                                                               string goodJetsCollectionName,
                                                                               string goodBJetsCollectionName) {
  auto extraCollectionsDescriptions = event->GetEvent()->GetExtraCollectionsDescriptions();
  auto goodJetsPtCutsIt = extraCollectionsDescriptions[goodJetsCollectionName].allCuts.find("pt");
  auto goodBJetsPtCutsIt = extraCollectionsDescriptions[goodBJetsCollectionName].allCuts.find("pt");
  pair<float, float> goodJetPtCuts;
  pair<float, float> goodBJetPtCuts;
  if (goodJetsPtCutsIt != extraCollectionsDescriptions[goodJetsCollectionName].allCuts.end()) {
    goodJetPtCuts = goodJetsPtCutsIt->second;
  } else {
    error() << "Good jet pt cuts not defined - it is needed for jet energy resolution" << endl;
    return make_tuple(make_pair(-1.f, -1.f), make_pair(-1.f, -1.f));
  }
  if (goodBJetsPtCutsIt != extraCollectionsDescriptions[goodBJetsCollectionName].allCuts.end()) {
    goodBJetPtCuts = goodBJetsPtCutsIt->second;
  } else {
    goodBJetPtCuts = goodJetPtCuts;
  }
  return make_tuple(goodJetPtCuts, goodBJetPtCuts);
}

void NanoEventProcessor::UpdateNPassingJetsForPt(float newJetPt, string name, map<string, int> &nPassingGoodJets,
                                                 map<string, int> &nPassingGoodBJets, pair<float, float> goodJetPtCuts,
                                                 pair<float, float> goodBJetPtCuts, bool isGoodJet, bool isGoodBJet) {
  if (nPassingGoodJets.find(name) == nPassingGoodJets.end()) {
    nPassingGoodJets[name] = 0;
    nPassingGoodBJets[name] = 0;
  }
  if (isGoodJet && newJetPt >= goodJetPtCuts.first && newJetPt <= goodJetPtCuts.second) { nPassingGoodJets[name]++; }
  if (isGoodBJet && newJetPt >= goodBJetPtCuts.first && newJetPt <= goodBJetPtCuts.second) {
    nPassingGoodBJets[name]++;
  }
}

void NanoEventProcessor::UpdateMETDifferenceForPt(const shared_ptr<NanoJet> nanoJet, float newJetPt, float oldJetPt,
                                                  string name, map<string, float> &totalPxDifference,
                                                  map<string, float> &totalPyDifference) {
  if (totalPxDifference.find(name) == totalPxDifference.end()) {
    totalPxDifference[name] = 0;
    totalPyDifference[name] = 0;
  }
  totalPxDifference[name] += nanoJet->GetPxDifference(newJetPt, oldJetPt);
  totalPyDifference[name] += nanoJet->GetPyDifference(newJetPt, oldJetPt);
}

void NanoEventProcessor::UpdateSFsForJetJEC(map<string, float> &jecSFs, map<string, int> nPassingGoodJets,
                                            map<string, int> nPassingGoodBJets, pair<float, float> goodJetCuts,
                                            pair<float, float> goodBJetCuts) {
  for (auto &[name, nPassingJets] : nPassingGoodJets) {
    jecSFs[name] = 0.0;
    if (nPassingGoodJets[name] < goodJetCuts.first || nPassingGoodJets[name] > goodJetCuts.second) { continue; }
    if (nPassingGoodBJets[name] < goodBJetCuts.first || nPassingGoodBJets[name] > goodBJetCuts.second) { continue; }
    jecSFs[name] = 1.0;
  }
}

void NanoEventProcessor::UpdateSFsForMETJEC(const shared_ptr<NanoEvent> event, map<string, float> &metSFs,
                                            map<string, float> totalPxDifference, map<string, float> totalPyDifference,
                                            pair<float, float> metPtCuts) {
  for (auto &[name, pxDifference] : totalPxDifference) {
    metSFs[name] = 0.0;
    float newMetPt = PropagateMET(event, totalPxDifference[name], totalPyDifference[name]);
    if (newMetPt < metPtCuts.first || newMetPt > metPtCuts.second) { continue; }
    metSFs[name] = 1.0;
  }
}

void NanoEventProcessor::ApplyJetEnergyResolution(const shared_ptr<NanoEvent> event) {
  float rho = event->Get(rhoBranchName);
  ULong64_t eventID = event->Get(eventIDBranchName);
  auto jets = event->GetCollection("Jet");
  map<string, float> totalPxDifference, totalPyDifference;
  for (auto jet : *jets) {
    float pt_unsmeared = asNanoJet(jet)->GetPt();
    asNanoJet(jet)->AddSmearedPtByResolution(rho, eventID, event);
    float pt_smeared = jet->Get("pt_smeared");
    UpdateMETDifferenceForPt(asNanoJet(jet), pt_smeared, pt_unsmeared, "met_jer", totalPxDifference, totalPyDifference);
  }
  string metBranch = event->GetUpdatedMetBranchName();
  if (IsDataEvent(event)) {
    event->GetEvent()->UpdateMetVariables(metBranch + "_smeared", (float)event->GetMetPt(), (float)event->GetMetPhi());
    return;
  }
  float newMetPt = PropagateMET(event, totalPxDifference["met_jer"], totalPyDifference["met_jer"]);
  event->GetEvent()->UpdateMetVariables(metBranch + "_smeared", newMetPt, (float)event->GetMetPhi());
}

tuple<map<string, float>, map<string, float>> NanoEventProcessor::GetJetMETEnergyResolutionUncertainties(
    const shared_ptr<NanoEvent> event, string allJetsCollectionName, string goodJetsCollectionName,
    string goodBJetsCollectionName, pair<float, float> goodJetCuts, pair<float, float> goodBJetCuts,
    pair<float, float> metPtCuts) {
  auto &scaleFactorsManager = ScaleFactorsManager::GetInstance();
  map<string, float> jer = {{"systematic", 1.0}, {"jer_up", 1.0}, {"jer_down", 1.0}};
  map<string, float> met = {{"systematic", 1.0}, {"met_jer_up", 1.0}, {"met_jer_down", 1.0}};
  if (!scaleFactorsManager.ShouldApplyScaleFactor("jer") && !scaleFactorsManager.ShouldApplyVariation("jer")) {
    return make_tuple(jer, met);
  }

  auto goodJetCollection = event->GetCollection(goodJetsCollectionName);
  auto goodBJetCollection = event->GetCollection(goodBJetsCollectionName);

  auto [goodJetPtCuts, goodBJetPtCuts] = GetJetPtCuts(event, goodJetsCollectionName, goodBJetsCollectionName);
  if (goodJetPtCuts.first < 0) {
    error() << "Good jet pt cuts not defined - it is needed for jet energy resolution" << endl;
    return make_tuple(jer, met);
  }

  auto jets = event->GetCollection(allJetsCollectionName);
  map<string, int> nPassingGoodJets, nPassingGoodBJets;
  map<string, float> totalPxDifference, totalPyDifference;
  vector<string> pt_variation_names = {"up", "down"};
  for (auto jet : *jets) {
    auto nanoJet = asNanoJet(jet);
    float pt_smeared_nom = nanoJet->Get("pt_smeared");

    const bool isGoodJet = nanoJet->IsInCollection(goodJetCollection);
    const bool isGoodBJet = nanoJet->IsInCollection(goodBJetCollection);

    for (auto name : pt_variation_names) {
      float pt_smeared_variation = nanoJet->Get("pt_smeared_" + name);

      UpdateNPassingJetsForPt(pt_smeared_variation, "jer_" + name, nPassingGoodJets, nPassingGoodBJets, goodJetPtCuts,
                              goodBJetPtCuts, isGoodJet, isGoodBJet);

      UpdateMETDifferenceForPt(nanoJet, pt_smeared_variation, pt_smeared_nom, "met_jer_" + name, totalPxDifference,
                               totalPyDifference);
    }
  }
  UpdateSFsForJetJEC(jer, nPassingGoodJets, nPassingGoodBJets, goodJetCuts, goodBJetCuts);
  UpdateSFsForMETJEC(event, met, totalPxDifference, totalPyDifference, metPtCuts);

  return make_tuple(jer, met);
}

map<string, float> NanoEventProcessor::GetMETUnclusteredEnergyUncertainties(const shared_ptr<NanoEvent> event,
                                                                            pair<float, float> metPtCuts) {
  map<string, float> scaleFactors = {{"systematic", 1.0}};

  auto &scaleFactorsManager = ScaleFactorsManager::GetInstance();
  if (!scaleFactorsManager.ShouldApplyVariation("metUnclEnergy")) { return scaleFactors; }

  float metPt = event->GetMetPt();
  float metPhi = event->GetMetPhi();
  float metPx = metPt * cos(metPhi);
  float metPy = metPt * sin(metPhi);

  float deltaUnclustEnUpDeltaX = event->Get("MET_MetUnclustEnUpDeltaX");
  float deltaUnclustEnUpDeltaY = event->Get("MET_MetUnclustEnUpDeltaY");
  float metPx_up = metPx + deltaUnclustEnUpDeltaX;
  float metPx_down = metPx - deltaUnclustEnUpDeltaX;
  float metPy_up = metPy + deltaUnclustEnUpDeltaY;
  float metPy_down = metPy - deltaUnclustEnUpDeltaY;

  float met_up = sqrt(metPx_up * metPx_up + metPy_up * metPy_up);
  float met_down = sqrt(metPx_down * metPx_down + metPy_down * metPy_down);

  scaleFactors["MET_unclusteredEnergy_up"] = 1.0;
  scaleFactors["MET_unclusteredEnergy_down"] = 1.0;
  if (met_up < metPtCuts.first || met_up > metPtCuts.second) { scaleFactors["MET_unclusteredEnergy_up"] = 0.0; }
  if (met_down < metPtCuts.first || met_down > metPtCuts.second) { scaleFactors["MET_unclusteredEnergy_down"] = 0.0; }

  return scaleFactors;
}

void NanoEventProcessor::ApplyMETXYcorrections(const shared_ptr<NanoEvent> event) {
  auto &scaleFactorsManager = ScaleFactorsManager::GetInstance();
  if (!scaleFactorsManager.ShouldApplyScaleFactor("metXYcorrection")) { return; }

  float met_pt = event->GetMetPt();
  float met_phi = event->GetMetPhi();
  // METXYCorr_Met_MetPhi operates on (pt, phi); no need to compute (px, py) here.

  int npv = event->GetAs<int>("PV_npvs");
  uint run = event->Get("run");
  bool isMC = !IsDataEvent(event);
  pair<double, double> corrected_met = METXYCorr_Met_MetPhi(met_pt, met_phi, run, year, isMC, npv, true);
  float met_pt_corr = corrected_met.first;
  float met_phi_corr = corrected_met.second;

  string metBranch = event->GetUpdatedMetBranchName();
  event->GetEvent()->UpdateMetVariables(metBranch + "_XYcorr", met_pt_corr, met_phi_corr);
}

map<string, float> NanoEventProcessor::GetMETXYScaleFactors(const shared_ptr<NanoEvent> event,
                                                            pair<float, float> metPtCuts) {
  float met_pt = event->GetMetPt();

  map<string, float> scaleFactors = {{"systematic", 1.0}};
  if (met_pt < metPtCuts.first || met_pt > metPtCuts.second) { scaleFactors["systematic"] = 0.0; }
  return scaleFactors;
}
