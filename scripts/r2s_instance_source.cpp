#include <openmc/capi.h>
#include <openmc/source.h>
#include <openmc/settings.h>
#include <pugixml.hpp>
#include <memory>
#include <stdexcept>
#include <string>

// OpenMC supplies the spectrum, angular distribution and RNG. The extra
// predicate distinguishes repeated instances whose world-space boxes intersect.
class InstanceSource final : public openmc::Source {
public:
  explicit InstanceSource(const std::string& path) {
    pugi::xml_document doc;
    if (!doc.load_file(path.c_str())) throw std::runtime_error("Cannot read R2S source " + path);
    auto node = doc.child("source");
    cell_ = node.attribute("cell").as_int(-1);
    instance_ = node.attribute("instance").as_int(-1);
    proposal_ = std::make_unique<openmc::IndependentSource>(node);
  }

  openmc::SourceSite sample(uint64_t* seed) const override {
    for (uint64_t attempts = 1; ; ++attempts) {
      auto site = proposal_->sample_with_constraints(seed);
      double point[] = {site.r.x, site.r.y, site.r.z};
      int32_t index, instance, id;
      if (openmc_find_cell(point, &index, &instance) == 0 && instance == instance_
          && openmc_cell_get_id(index, &id) == 0 && id == cell_) return site;
      if (attempts >= openmc::EXTSRC_REJECT_THRESHOLD &&
          1.0 / attempts < openmc::settings::source_rejection_fraction)
        throw std::runtime_error("R2S source cannot locate cell " + std::to_string(cell_) +
                                 " instance " + std::to_string(instance_) + " in its sampling box");
    }
  }
  double strength() const override { return proposal_->strength(); }

private:
  int cell_, instance_;
  std::unique_ptr<openmc::IndependentSource> proposal_;
};

extern "C" std::unique_ptr<openmc::Source> openmc_create_source(std::string parameters) {
  return std::make_unique<InstanceSource>(parameters);
}
