from ROOT import TCanvas, gStyle, THStack, TEfficiency, TMultiGraph
import ROOT
import os
import os.path
import copy
from array import array

from Sample import SampleType
from Styler import Styler
from HistogramNormalizer import HistogramNormalizer
from CmsLabelsManager import CmsLabelsManager
from Logger import info, warn, error, fatal, install_root_warning_collector


class HistogramPlotter:
  def __init__(self, config):
    install_root_warning_collector()
    gStyle.SetOptStat(0)

    self.config = config

    self.normalizer = HistogramNormalizer(config)
    self.styler = Styler(config)
    self.cmsLabelsManager = CmsLabelsManager(config)

    self.legends = {}

    self.stacks = {sample_type: self.__getStackDict(
        sample_type) for sample_type in SampleType}
    self.combined_stacks = {sample_type: self.__getStackDict(
        sample_type) for sample_type in SampleType}

    self.combined_hists = {sample_type: self.__getStackDict(
        sample_type) for sample_type in SampleType}

    if hasattr(self.config, "histogramsRatio"):
      self.ratiohists = {sample_type: self.__getRatioDict(
          sample_type) for sample_type in SampleType}
    else:
      self.ratiohists = None

    self.histsAndSamples = {}
    self.hists2d = {sample_type: {} for sample_type in SampleType}

    self.data_included = any(
        sample.type == SampleType.data for sample in self.config.samples)
    self.backgrounds_included = any(
        sample.type == SampleType.background for sample in self.config.samples)

    self.show_ratios = self.backgrounds_included and self.data_included and self.config.show_ratio_plots

    self.histosamples = []
    self.ratiosamples = []
    self.histosamples2D = []
    self.data_integral = {}
    self.total_backgrounds_integral = {}

    if hasattr(self.config, "bkgRawEventsThreshold"):
      self.bkgRawEventsThreshold = self.config.bkgRawEventsThreshold
    else:
      self.bkgRawEventsThreshold = 0

    self.output_formats = ["pdf"]
    if hasattr(self.config, "output_formats"):
      self.output_formats = self.config.output_formats

    if not os.path.exists(self.config.output_path):
      os.makedirs(self.config.output_path)
    info(f"Output directory: {os.path.abspath(self.config.output_path)}")

    self.minIntegral = 1e-99
    if hasattr(self.config, "minIntegral"):
      self.minIntegral = self.config.minIntegral

  def __save_canvas(self, canvas, path):
    original_error_level = ROOT.gErrorIgnoreLevel
    ROOT.gErrorIgnoreLevel = ROOT.kError
    try:
      canvas.SaveAs(path)
    finally:
      ROOT.gErrorIgnoreLevel = original_error_level

  def __histosampleExists(self, hist, sample):
    for h, s in self.histosamples:
      if h.getName() == hist.getName() and s.name == sample.name:
        return True
    return False

  def __histosample2DExists(self, hist, sample):
    for h, s in self.histosamples2D:
      if h.getName() == hist.getName() and s.name == sample.name:
        return True
    return False

  def __histosampleRatioExists(self, hist_pass, hist_tot, sample):
    for h_pass, h_tot, s in self.ratiosamples:
      if h_pass.getName() == hist_pass.getName()+'_pass' and h_tot.getName() == hist_tot.getName()+'_tot' and s.name == sample.name:
        return True
    return False

  def addHistosample(self, hist, sample, input_file):
    if self.__histosampleExists(hist, sample):
      # warn(f"Skipping adding histogram {hist.getName()} for sample {sample.name} because it already exists")
      return
    hist.load(input_file)

    if not hist.isGood():
      warn("Some histograms were missing for some of the samples.")
      return

    if sample.type == SampleType.background and hist.entries < self.bkgRawEventsThreshold:
      return

    self.histosamples.append((copy.deepcopy(hist), copy.deepcopy(sample)))

  def addHistosample2D(self, hist, sample, input_file):
    if self.__histosample2DExists(hist, sample):
      warn(f"Skipping adding 2D histogram {hist.getName()} for sample {sample.name} because it already exists")
      return
    hist.load(input_file)

    if not hist.isGood():
      warn(
          f"Some histograms were missing for some of the samples.")
      return

    self.histosamples2D.append((copy.deepcopy(hist), sample))

  def addHistosampleRatio(self, input_hist_pass, input_hist_tot, sample, input_file):
    if self.__histosampleRatioExists(input_hist_pass, input_hist_tot, sample):
      warn(
          f"Skipping adding ratio histogram for {input_hist_pass.getName()} / {input_hist_tot.getName()} for sample {sample.name} because it already exists")
      return
    input_hist_pass.load(input_file)
    input_hist_tot.load(input_file)

    if not input_hist_pass.isGood():
      warn(
          f"No good histogram {input_hist_pass.getName()} for sample {sample.name}")
      return
    if not input_hist_tot.isGood():
      warn(
          f"No good histogram {input_hist_tot.getName()} for sample {sample.name}")
      return

    hist_pass = copy.deepcopy(input_hist_pass)
    hist_pass.name = input_hist_pass.getName()+'_pass'
    hist_tot = copy.deepcopy(input_hist_tot)
    hist_tot.name = input_hist_tot.getName()+'_tot'

    self.ratiosamples.append((copy.deepcopy(hist_pass), copy.deepcopy(hist_tot), sample))

  def setupLegends(self):
    already_added = []

    for hist, sample in self.histosamples:
      if hist.getName() not in self.legends.keys():
        self.legends[hist.getName()] = {}

      if sample.custom_legend is not None:
        self.legends[hist.getName()][sample.legend_description] = sample.custom_legend.getRootLegend()
      elif (hist.getName(), sample.type) not in already_added:
        legend = self.config.legends[sample.type] if hasattr(self.config, "legends") else None
        self.legends[hist.getName()][sample.type] = legend.getRootLegend() if legend is not None else None
        already_added.append((hist.getName(), sample.type))

    combined_categories_str = ""
    for cat in self.config.combined_categories:
      combined_categories_str += cat

    for hist_name, sample_dict in list(self.legends.items()):
      combined_categories_name = ""
      for cat in self.config.combined_categories:
        if cat in hist_name:
          combined_categories_name = hist_name.replace(cat, combined_categories_str)
          break
      if combined_categories_name != "":
        if combined_categories_name not in self.legends:
          self.legends[combined_categories_name] = {}
          print(f"-------------- combined_categories_name: {combined_categories_name}")
        for sample_type, leg in sample_dict.items():
          if (combined_categories_name, sample_type) not in already_added:
            self.legends[combined_categories_name][sample_type] = copy.deepcopy(leg)
            already_added.append((combined_categories_name, sample_type))

    for hist_pass, hist_tot, sample in self.ratiosamples:
      hist = copy.deepcopy(hist_pass)
      hist.name = hist.name.replace("pass", "ratio")
      if hist.getName() not in self.legends.keys():
        self.legends[hist.getName()] = {}

      if sample.custom_legend is not None:
        self.legends[hist.getName(
        )][sample.legend_description] = sample.custom_legend.getRootLegend()
      elif (hist.getName(), sample.type) not in already_added:
        self.legends[hist.getName(
        )][sample.type] = self.config.legends[sample.type].getRootLegend()
        already_added.append((hist.getName(), sample.type))

  def __getDataIntegral(self, input_hist):
    if input_hist.getName() in self.data_integral.keys():
      return self.data_integral[input_hist.getName()]
    return None

  def __getBackgroundIntegral(self, input_hist):
    if input_hist.getName() in self.total_backgrounds_integral.keys():
      return self.total_backgrounds_integral[input_hist.getName()]
    return None

  def __sortHistosamples(self):
    if hasattr(self.config, "custom_stacks_order"):
      try:
        self.histosamples.sort(
            key=lambda x: self.config.custom_stacks_order.index(x[1].name))
      except ValueError:
        error(
            "Couldn't sort histograms by custom order. Falling back to default order.")

        for _, sample in self.histosamples:
          if sample.name not in self.config.custom_stacks_order:
            error(
                f"Couldn't find sample {sample.name} in custom order list.")

        self.histosamples.sort(
            key=lambda x: x[1].cross_section, reverse=False)
    else:
      self.histosamples.sort(
          key=lambda x: x[1].cross_section, reverse=False)

  def buildStacks(self):
    self.__sortHistosamples()

    # calculate valid histogram specific background cross sections
    for n, (hist, sample) in enumerate(self.histosamples):
      if sample.type != SampleType.background:
        continue

      hist.setup(sample)
      hist_normalized = self.normalizer.getBackgroundNormalizedToLumi(hist, sample)
      if hist.getName() in self.total_backgrounds_integral:
        self.total_backgrounds_integral[hist.getName()
                                        ] += hist_normalized.Integral()
      else:
        self.total_backgrounds_integral[hist.getName()] = hist_normalized.Integral()

    # normalize and setup data for data integral
    for hist, sample in self.histosamples:
      if sample.type != SampleType.data:
        continue

      if not hist.isGood():
        warn(
            f"Some histograms were missing for some of the samples.")
        continue

      hist.setup(sample)
      self.data_integral[hist.getName()] = hist.hist.Integral()

    # normalize background
    for hist, sample in self.histosamples:
      if sample.type != SampleType.background:
        continue

      if not hist.isGood():
        warn(
            f"Some histograms were missing for some of the samples.")
        continue

      self.normalizer.normalize(hist, sample, self.__getDataIntegral(
          hist), self.__getBackgroundIntegral(hist))

    self.normalizer.print_to_data_scales()

    # normalize signal
    for hist, sample in self.histosamples:
      if sample.type != SampleType.signal:
        continue

      if not hist.isGood():
        warn(
            f"Some histograms were missing for some of the samples.")
        continue

      hist.setup(sample)

      self.normalizer.normalize(hist, sample, self.__getDataIntegral(
          hist), self.__getBackgroundIntegral(hist))

    combined_hists = {}
    combined_categories = []
    combined_categories_str = ""
    combined_hist_names = []
    for cat in self.config.combined_categories:
      combined_categories.append(cat)
      combined_categories_str += cat
    for hist, sample in self.histosamples:
      if not hist.isGood():
        warn(
            f"Some histograms were missing for some of the samples.")
        continue

      if hist.getName().endswith('_ratio') or hist.getName().endswith('_denom'):
        continue
      
      self.stacks[sample.type][hist.getName()].Add(hist.hist)

      key = sample.type if sample.custom_legend is None else sample.legend_description
      opt = self.config.legends[sample.type].options if hasattr(self.config, "legends") else None

      options = opt if sample.custom_legend is None else sample.custom_legend.options

      if sample.legend_description != "" and self.legends[hist.getName()][key] is not None:
        # self.legends[hist.getName()][key].AddEntry(hist.hist, sample.legend_description, options)
        if sample.type not in combined_hists:
          combined_hists[sample.type] = {}
        if hist.getName() not in combined_hists[sample.type]:
          combined_hists[sample.type][hist.getName()] = {}
        if sample.legend_description not in combined_hists[sample.type][hist.getName()]:
          combined_hists[sample.type][hist.getName()][sample.legend_description] = {
            "hist": copy.deepcopy(hist),
            "histhist": copy.deepcopy(hist.hist),
            "options": options,
          }
        else:
          combined_hists[sample.type][hist.getName()][sample.legend_description]["histhist"].Add(copy.deepcopy(hist.hist))
    
    for sample_type, hist_dict in combined_hists.items():
      # First pass: build map from combined_hist_name -> list of source hist_names
      combined_to_sources = {}
      for hist_name in hist_dict.keys():
        for cat in combined_categories:
          if cat in hist_name:
            combined_hist_name = hist_name.replace(cat, combined_categories_str)
            if combined_hist_name not in combined_to_sources:
              combined_to_sources[combined_hist_name] = []
            combined_to_sources[combined_hist_name].append(hist_name)
            break

      # Second pass: process individual hist_names as before
      for hist_name, groups in hist_dict.items():
        sorted_groups = sorted(
          groups.items(),
          key=lambda item: item[1]["histhist"].Integral()
        )
        for legend_name, data in sorted_groups:
          hist_ = data["hist"]
          hist = data["histhist"]
          options = data["options"]
          if sample.type == SampleType.background and hist.Integral() < self.minIntegral:
            warn(f"Background sample sums in {legend_name} have normalized events less than {self.minIntegral}, excluded from plots")
            continue
          self.combined_stacks[sample_type][hist_name].Add(hist)
          if self.legends[hist_name][legend_name] is not None:
            self.legends[hist_name][legend_name].AddEntry(hist, legend_name, options)

      # Third pass: merge all source hist_names into each combined_hist_name
      for combined_hist_name, source_hist_names in combined_to_sources.items():
          # Accumulate per legend_name across all source hist_names
          merged = {}  # legend_name -> {"hist": TH1, "hist_": hist_, "options": options}
          for hist_name in source_hist_names:
              groups = hist_dict[hist_name]
              sorted_groups = sorted(
                  groups.items(),
                  key=lambda item: item[1]["histhist"].Integral()
              )
              for legend_name, data in sorted_groups:
                  hist_ = data["hist"]
                  hist = data["histhist"]
                  options = data["options"]
                  if sample.type == SampleType.background and hist.Integral() < self.minIntegral:
                      continue
                  if legend_name not in merged:
                      merged[legend_name] = {"hist": copy.deepcopy(hist), "hist_": hist_, "options": options}
                  else:
                      merged[legend_name]["hist"].Add(hist)  # sum into existing TH1
          # Now add one TH1 per legend_name to the stack
          for legend_name, data in sorted(merged.items(), key=lambda item: item[1]["hist"].Integral()):
              hist = data["hist"]
              hist_ = data["hist_"]
              options = data["options"]

              if combined_hist_name not in combined_hist_names:
                  combined_hist_names.append(combined_hist_name)
                  combined_histogram = copy.deepcopy(hist_)
                  combined_histogram.name = combined_hist_name
                  self.config.histograms = self.config.histograms + (combined_histogram,)

              self.stacks[sample_type][combined_hist_name].Add(hist)
              self.combined_stacks[sample_type][combined_hist_name].Add(hist)

              if self.legends[combined_hist_name][legend_name] is not None:
                  self.legends[combined_hist_name][legend_name].AddEntry(hist, legend_name, options)

    # for sample_type, hist_dict in combined_hists.items():
    #   for hist_name, groups in hist_dict.items():
    #     sorted_groups = sorted(
    #       groups.items(),
    #       key=lambda item: item[1]["histhist"].Integral()
    #     )
    #     combined_hist_name = ""
    #     for cat in combined_categories:
    #       if cat in hist_name:
    #         combined_hist_name = hist_name.replace(cat, combined_categories_str)
    #         break
    #     for legend_name, data in sorted_groups:
    #       hist_ = data["hist"]
    #       hist = data["histhist"]
    #       options = data["options"]
    #       if sample.type == SampleType.background and hist.Integral() < self.minIntegral:
    #         warn(f"Background sample sums in {legend_name} have normalized events less than {self.minIntegral}, excluded from plots")
    #         continue
    #       self.combined_stacks[sample_type][hist_name].Add(hist)
    #       if self.legends[hist_name][legend_name] is not None:
    #         self.legends[hist_name][legend_name].AddEntry(hist, legend_name, options)
                  
    #       if combined_hist_name != "":
    #         if combined_hist_name not in combined_hist_names:
    #           combined_hist_names.append(combined_hist_name)
    #           combined_histogram = copy.deepcopy(hist_)
    #           combined_histogram.name = combined_hist_name
    #           self.config.histograms = self.config.histograms + (combined_histogram,)
            
    #         # print(f"hist_name: {hist_name}")
    #         # print(f"combined_hist_name: {combined_hist_name}")
    #         self.stacks[sample_type][combined_hist_name].Add(copy.deepcopy(hist))
    #         self.combined_stacks[sample_type][combined_hist_name].Add(copy.deepcopy(hist))

    #         if self.legends[combined_hist_name][legend_name] is not None:
    #           self.legends[combined_hist_name][legend_name].AddEntry(hist, legend_name, options)


  def addHists2D(self, input_file, sample):
    if not hasattr(self.config, "histograms2D"):
      return

    for hist in self.config.histograms2D:
      hist.load(input_file)

      if not hist.isGood():
        warn(
            f"Some histograms were missing for some of the samples.")
        continue

      hist.setup()
      self.hists2d[sample.type][hist.getName()] = hist.hist

  def buildStacksRatio(self):
    if not hasattr(self.config, "histogramsRatio"):
      return

    for hist_pass, hist_tot, sample in self.ratiosamples:

      self.normalizer.normalize(hist_pass, sample, self.__getDataIntegral(
          hist_pass), self.__getBackgroundIntegral(hist_pass))
      self.normalizer.normalize(hist_tot, sample, self.__getDataIntegral(
          hist_tot), self.__getBackgroundIntegral(hist_tot))

      hist_pass.setup(sample)
      hist_tot.setup(sample)

      hist_ratio = copy.deepcopy(hist_pass)
      hist_ratio.name = hist_ratio.name.replace("pass", "ratio")
      hist = TEfficiency()
      hist.SetName(hist_ratio.getName())
      hist.SetTitle(hist_ratio.getName())

      hist_pass.hist.Sumw2(False)
      hist_tot.hist.Sumw2(False)
      hist.SetPassedHistogram(hist_pass.hist, "f")
      hist.SetTotalHistogram(hist_tot.hist, "f")

      graph = hist.CreateGraph()
      hist_ratio.hist = graph

      hist_ratio.setupRatio(sample)
      self.ratiohists[sample.type][hist_ratio.getName()].Add(hist_ratio.hist)

      key = sample.type if sample.custom_legend is None else sample.legend_description
      self.legends[hist_ratio.getName()][key].AddEntry(
          hist_ratio.hist, sample.legend_description, self.config.legends[sample.type].options)

  def __drawLineAtOne(self, canvas, ratio_stack):
    if not self.show_ratios or ratio_stack is None:
      return

    ratio_histogram = ratio_stack.GetHistogram()
    if ratio_histogram is None:
      return
    x_axis = ratio_histogram.GetXaxis()
    x_min = x_axis.GetXmin()
    x_max = x_axis.GetXmax()

    global line
    line = ROOT.TGraph(
        2, array('d', [x_min, x_max]), array('d', [1.0, 1.0]))
    line.SetLineColor(ROOT.kBlack)
    line.SetLineStyle(ROOT.kDashed)
    line.SetBit(ROOT.TGraph.kClipFrame)

    canvas.cd(2)
    line.Draw("L same")

  def __drawRatioPlot(self, canvas, hist):
    if not self.show_ratios:
      return None

    global ratio_hist
    ratio_hist = self.__getRatioStack(hist)
    if ratio_hist:

      canvas.cd(2)
      ratio_hist.Draw("p e0")
      ratio_histograms = ratio_hist.GetStack()
      source_histograms = ([ratio_histograms.Last()]
                           if ratio_histograms and ratio_histograms.GetSize() > 0
                           else None)
      self.styler.setupFigure(
          ratio_hist, hist, is_ratio=True, source_histograms=source_histograms)
    return ratio_hist

  def __drawUncertainties(self, canvas, hist):
    global background_uncertainty_hist
    background_uncertainty_hist = self.__getBackgroundUncertaintyHist(hist)
    if background_uncertainty_hist is None:
      return

    canvas.cd(1)
    self.styler.setupUncertaintyHistogram(background_uncertainty_hist)
    background_uncertainty_hist.Draw("same e2")

    if not self.show_ratios:
      return

    global ratio_uncertainty
    ratio_uncertainty = background_uncertainty_hist.Clone(
        "ratio_uncertainty_"+hist.getName())
    ratio_uncertainty.Divide(ratio_uncertainty)

    canvas.cd(2)
    ratio_uncertainty.Draw("same e2")

  def __drawLegends(self, canvas, hist):
    canvas.cd(1)

    if hist.getName() not in self.legends:
      warn(f"Couldn't find legends for some histograms.")
      return

    for legend in self.legends[hist.getName()].values():
      if legend is not None:
        legend.Draw()

  def _hist_to_graph(self, hist):

    n = hist.GetNbinsX()
    x = []
    y = []
    ex = []
    ey_up = []
    ey_down = []

    for i in range(1, n+1):
      x.append(hist.GetBinCenter(i))
      y.append(hist.GetBinContent(i))
      ex.append(hist.GetBinWidth(i)/2)
      ey_up.append(hist.GetBinErrorUp(i))
      ey_down.append(hist.GetBinErrorLow(i))

    return ROOT.TGraphAsymmErrors(n, array('d', x), array('d', y), array('d', ex), array('d', ex), array('d', ey_down), array('d', ey_up))

  def __drawHists(self, canvas, hist):
    canvas.cd(1)

    firstPlotted = False

    for sample_type in SampleType:
      options = self.config.plotting_options[sample_type]
      options = f"{options} same" if firstPlotted else options
      stack = self.stacks[sample_type][hist.getName()]
      if stack.GetNhists() > 0:
        stack.Draw(options)
        self.styler.setupFigure(stack, hist)
        firstPlotted = True

    # Apply automatic limits only after every sample has been drawn.  A
    # THStack's axis is established by its first draw, while subsequent
    # stacks (signals/data) can contain larger contributions.
    plotted_histograms = self.__getPlottedHistograms(hist)

    first_stack = next((self.stacks[sample_type][hist.getName()]
                        for sample_type in SampleType
                        if self.stacks[sample_type][hist.getName()].GetNhists() > 0), None)
    if first_stack is not None:
      self.styler.setupFigure(first_stack, hist, source_histograms=plotted_histograms)

  def __drawRatioHists(self, canvas, hist):
    canvas.cd(1)

    firstPlotted = False

    for sample_type in SampleType:
      options = ""
      options = f"{options} same" if firstPlotted else options
      ratio = self.ratiohists[sample_type][hist.getName()]
      ratio.Draw(options)
      self.styler.setupFigure(ratio, hist, False)

      firstPlotted = True

  def __setup_canvas(self, canvas, hist):
    if self.show_ratios:
      canvas.Divide(1, 2)
      self.styler.setup_ratio_pad(canvas.GetPad(2))
      self.styler.setup_main_pad_with_ratio(canvas.GetPad(1))
    else:
      canvas.Divide(1, 1)
      self.styler.setup_main_pad_without_ratio(canvas.GetPad(1))

    canvas.GetPad(1).SetLogx(hist.log_x)
    canvas.GetPad(1).SetLogy(hist.log_y)

  def __getPlottedHistograms(self, hist):
    plotted_histograms = []
    for sample_type in SampleType:
      stack = self.stacks[sample_type][hist.getName()]
      if stack.GetNhists() == 0:
        continue
      stack_histograms = stack.GetStack()
      if stack_histograms and stack_histograms.GetSize() > 0:
        plotted_histograms.append(stack_histograms.Last())
    return plotted_histograms

  def __configureAutomaticMargins(self):
    if self.styler.plotMargins is not None:
      return

    y_ranges = []
    for hist in self.config.histograms:
      sources = self.__getPlottedHistograms(hist)
      if sources:
        y_ranges.append(
            self.styler.getYAxisRangeForLayout(hist, sources))

      if not self.show_ratios:
        continue
      ratio_stack = self.__getRatioStack(hist)
      if ratio_stack is None or ratio_stack.GetNhists() == 0:
        continue
      ratio_sources = [item for item in ratio_stack.GetHists()]
      y_ranges.append(self.styler.getYAxisRangeForLayout(
          hist, ratio_sources, is_ratio=True))

    self.styler.configureAutomaticMargins(y_ranges, self.config.canvas_size)

  def drawStacks(self):
    self.__configureAutomaticMargins()
    for hist in self.config.histograms:
      canvas = TCanvas(hist.getName(), hist.getName(
      ), self.config.canvas_size[0], self.config.canvas_size[1])
      self.__setup_canvas(canvas, hist)

      ratio_stack = self.__drawRatioPlot(canvas, hist)
      self.__drawLineAtOne(canvas, ratio_stack)
      self.__drawHists(canvas, hist)
      self.__drawUncertainties(canvas, hist)
      self.__drawLegends(canvas, hist)
      self.cmsLabelsManager.drawLabels(canvas.GetPad(1))

      # Keep every frame border identical and on top of plotted objects.
      pad_count = 2 if self.show_ratios else 1
      for pad_index in range(1, pad_count + 1):
        pad = canvas.GetPad(pad_index)
        frame = pad.GetFrame()
        frame.SetLineWidth(1)
        frame.SetBorderSize(1)
        frame.SetBorderMode(0)
        frame.SetFillColor(0)
        frame.SetFillStyle(0)
        pad.RedrawAxis()
      canvas.Update()

      for output_format in self.output_formats:
        path = self.config.output_path+"/"+hist.getName()+"."+output_format
        self.__save_canvas(canvas, path)

  def drawHists2D(self):
    if not hasattr(self.config, "histograms2D"):
      return

    for hist, sample in self.histosamples2D:
      if hist.hist is None or type(hist.hist) == ROOT.TObject:
        error(f"2D histogram {hist.getName()} for sample {sample.name} is not valid.")
        continue
      
      self.normalizer.normalize(hist, sample)

      hist_rebinned = hist.hist.Rebin2D(hist.x_rebin, hist.y_rebin)

      title = hist.getName() + "_" + sample.name
      canvas = TCanvas(
          title, title, self.config.canvas_size_2Dhists[0], self.config.canvas_size_2Dhists[1])
      canvas.cd()
      if self.styler.plotMargins is None:
        canvas.SetRightMargin(0.14)
      hist_rebinned.Draw("colz")
      self.styler.setupFigure2D(hist_rebinned, hist)

      canvas.SetLogz(hist.log_z)
      canvas.Update()
      self.__save_canvas(canvas, self.config.output_path+"/"+title+".pdf")

  def drawRatioStacks(self):
    if not hasattr(self.config, "histogramsRatio"):
      return

    for hist_nom, hist_denom in self.config.histogramsRatio:
      hist_nom.name = hist_nom.getName()+'_ratio'

      canvas = TCanvas(hist_nom.getName(), hist_nom.getName(), self.config.canvas_size[0], self.config.canvas_size[1])
      self.__setup_canvas(canvas, hist_nom)

      self.__drawRatioHists(canvas, hist_nom)
      self.__drawLegends(canvas, hist_nom)
      self.cmsLabelsManager.drawLabels(canvas.GetPad(1))

      canvas.Update()

      path = self.config.output_path+"/"+hist_nom.getName()+".pdf"
      self.__save_canvas(canvas, path)

  def __get_hists_sum(self, hist, doRatio=False):
    base_sample_type = SampleType.data if doRatio else SampleType.background

    try:
      # base_hist = self.stacks[base_sample_type][hist.getName()].GetHists()[
      #     0]
      base_hist = self.combined_stacks[base_sample_type][hist.getName()].GetHists()[
          0]
    except Exception:
      return None

    title = "backgrounds_" + \
        ("sum" if doRatio else "unc") + "_" + hist.getName()
    backgrounds_sum = base_hist.Clone(title)
    backgrounds_sum.Reset()

    for background_hist in self.combined_stacks[SampleType.background][hist.getName()].GetHists():
      backgrounds_sum.Add(background_hist)

    if not doRatio:
      return backgrounds_sum

    ratio_hist = base_hist.Clone("ratio_"+hist.getName())
    ratio_hist.Divide(backgrounds_sum)
    ratio_stack = THStack("ratio_stack_"+hist.getName(),
                          "ratio_stack_"+hist.getName())
    ratio_stack.Add(ratio_hist)

    return ratio_stack

  def __getRatioStack(self, hist):
    return self.__get_hists_sum(hist, doRatio=True)

  def __getBackgroundUncertaintyHist(self, hist):
    uncertainty_hist = self.__get_hists_sum(hist, doRatio=False)

    if uncertainty_hist is None:
      return None

    if hist.error > 0:
      for i in range(1, uncertainty_hist.GetNbinsX()+1):
        bin_content = uncertainty_hist.GetBinContent(i)
        stat_error = uncertainty_hist.GetBinError(i)
        syst_error = bin_content * hist.error
        uncertainty_hist.SetBinError(i, (stat_error**2 + syst_error**2)**(1/2))

    return uncertainty_hist

  def __getStackDict(self, sample_type):
    hists_dict = {}

    combined_categories_str = ""
    for cat in self.config.combined_categories:
      combined_categories_str += cat

    for hist in self.config.histograms:
      title = hist.getName() + sample_type.name
      hists_dict[hist.getName()] = ROOT.THStack(title, title)

      combined_hist_name = ""
      for cat in self.config.combined_categories:
          if cat in hist.getName():
            combined_hist_name = hist.getName().replace(cat, combined_categories_str)
            break
      if combined_hist_name != "":
        combined_title = combined_hist_name + sample_type.name
        hists_dict[combined_hist_name] = ROOT.THStack(combined_title, combined_title)

    return hists_dict

  def __getRatioDict(self, sample_type):
    hists_dict = {}

    for hist_nom, hist_denom in self.config.histogramsRatio:
      title = hist_nom.getName() + '_ratio_' + sample_type.name
      hists_dict[hist_nom.getName()+'_ratio'] = TMultiGraph(title, title)

    return hists_dict
